// FIT3143 Applied #2 — cuFile Compatibility Mode vs pageable/pinned POSIX baselines
//
// USE CASE
//   Test whether cuFileRead() in CPU-staged compatibility mode still outperforms
//   traditional pread() + synchronous cudaMemcpy(H2D) after replacing pageable
//   host memory with CUDA page-locked (pinned) memory.
//
//   A: pread() -> pageable CPU buffer -> cudaMemcpy(H2D) -> GPU
//   B: pread() -> pinned CPU buffer   -> cudaMemcpy(H2D) -> GPU
//   C: cuFileRead() with FORCE_COMPAT_MODE=true         -> GPU (CPU-staged)
//
//   All three methods: same Linux ext4 file, same byte count, same GPU buffer,
//   pre-sync then host-wall timer, complete before stopping timer. D2H checks
//   are OUTSIDE measured windows. Warm Linux page cache: NOT raw SSD throughput.
//
// RUN (Ubuntu WSL terminal, working directory = applied#2):
//   bash run_gds_pinned_benchmark_v2.sh
//
// DESTRUCTIVE SIDE EFFECTS (dedicated test files ONLY):
//   CREATES/OVERWRITES /work/fit3143_gds_benchmark_v2_input_64MiB.bin
//   CREATES/OVERWRITES ./gds_pinned_benchmark_v2.csv
//   CREATES/OVERWRITES ./gds_pinned_benchmark_v2.log (runner shell)
//
// IMPORTANT: WSL2 + GeForce consumer GPU here do NOT demonstrate native
// GPUDirect Storage / direct SSD-to-GPU DMA. This measures HOST elapsed time.

#include <cuda_runtime.h>
#include <cufile.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <string>
#include <unistd.h>
#include <vector>

namespace {
constexpr size_t kMiB = 1024ull * 1024ull;
constexpr size_t kMaxBytes = 64ull * kMiB;
constexpr const char* kInputPath = "/work/fit3143_gds_benchmark_v2_input_64MiB.bin";
constexpr const char* kCsvPath = "gds_pinned_benchmark_v2.csv";
// Six palindromic permutations give each method an equal share of all six
// positions. Repeat 2x for 24 measured trials per method / per file size.
constexpr int kWarmupCycles = 6;
constexpr int kMeasuredCycles = 12;
using Clock = std::chrono::steady_clock;

struct Resources {
    int fd = -1;
    bool driver_open = false;
    CUfileHandle_t file_handle = nullptr;
    void* gpu = nullptr;
    unsigned char* pinned = nullptr;

    ~Resources() {
        if (file_handle) cuFileHandleDeregister(file_handle);
        if (pinned) cudaFreeHost(pinned);
        if (gpu) cudaFree(gpu);
        if (driver_open) cuFileDriverClose();
        if (fd >= 0) close(fd);
    }
};

void check_cuda(cudaError_t code, const char* where) {
    if (code != cudaSuccess) {
        throw std::runtime_error(std::string(where) + ": " + cudaGetErrorString(code));
    }
}

void check_cufile(CUfileError_t code, const char* where) {
    if (code.err != CU_FILE_SUCCESS) {
        throw std::runtime_error(std::string(where) + ": cuFile err=" +
                                 std::to_string(static_cast<int>(code.err)) +
                                 ", CUDA err=" +
                                 std::to_string(static_cast<int>(code.cu_err)));
    }
}

double elapsed_ms(Clock::time_point start, Clock::time_point stop) {
    return std::chrono::duration<double, std::milli>(stop - start).count();
}

void make_input(const std::vector<unsigned char>& expected) {
    std::ofstream output(kInputPath, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw std::runtime_error(std::string("Cannot open file for writing: ") +
                                 kInputPath + " (make sure /work is writable ext4)");
    }
    output.write(reinterpret_cast<const char*>(expected.data()),
                 static_cast<std::streamsize>(expected.size()));
    output.close();
    if (!output) throw std::runtime_error("Input file creation failed");
}

void read_exact(int fd, unsigned char* destination, size_t bytes) {
    size_t received = 0;
    while (received < bytes) {
        const ssize_t ret = pread(fd, destination + received, bytes - received,
                                  static_cast<off_t>(received));
        if (ret < 0 && errno == EINTR) continue;
        if (ret < 0) throw std::runtime_error(std::string("pread failed: ") + strerror(errno));
        if (ret == 0) throw std::runtime_error("Unexpected EOF during pread");
        received += static_cast<size_t>(ret);
    }
}

struct Timings {
    double pread_ms = std::numeric_limits<double>::quiet_NaN();
    double h2d_ms = std::numeric_limits<double>::quiet_NaN();
    double total_ms = 0.0;
};

Timings posix_to_gpu(int fd, unsigned char* host, void* gpu, size_t bytes,
                     const char* label) {
    // CUDA page-locking/allocation has already happened before measurements.
    check_cuda(cudaDeviceSynchronize(), "POSIX pre-sync");
    const auto t0 = Clock::now();
    read_exact(fd, host, bytes);
    const auto t1 = Clock::now();
    check_cuda(cudaMemcpy(gpu, host, bytes, cudaMemcpyHostToDevice), label);
    check_cuda(cudaDeviceSynchronize(), "POSIX completion sync");
    const auto t2 = Clock::now();
    return {elapsed_ms(t0, t1), elapsed_ms(t1, t2), elapsed_ms(t0, t2)};
}

Timings cufile_to_gpu(CUfileHandle_t fh, void* gpu, size_t bytes) {
    check_cuda(cudaDeviceSynchronize(), "cuFile pre-sync");
    const auto start = Clock::now();
    const ssize_t read_bytes = cuFileRead(fh, gpu, bytes, 0, 0);
    if (read_bytes < 0) {
        throw std::runtime_error("cuFileRead failed with return " +
                                 std::to_string(read_bytes));
    }
    if (static_cast<size_t>(read_bytes) != bytes) {
        throw std::runtime_error("cuFileRead short read: " +
                                 std::to_string(read_bytes) + "/" + std::to_string(bytes));
    }
    check_cuda(cudaDeviceSynchronize(), "cuFile completion sync");
    const auto stop = Clock::now();
    // Cannot break cuFile's internal CPU staging and GPU transfer into pieces.
    return {std::numeric_limits<double>::quiet_NaN(),
            std::numeric_limits<double>::quiet_NaN(), elapsed_ms(start, stop)};
}

void verify_gpu(const char* label, const std::vector<unsigned char>& expected,
                std::vector<unsigned char>& actual, void* gpu, size_t bytes) {
    // D2H is deliberately OUTSIDE the timing interval.
    check_cuda(cudaMemcpy(actual.data(), gpu, bytes, cudaMemcpyDeviceToHost),
               "D2H correctness check");
    auto mismatch = std::mismatch(expected.begin(), expected.begin() + bytes,
                                  actual.begin());
    if (mismatch.first != expected.begin() + bytes) {
        const size_t index = static_cast<size_t>(mismatch.first - expected.begin());
        throw std::runtime_error(std::string(label) + " byte mismatch at " +
                                 std::to_string(index) + " (expected=" +
                                 std::to_string(expected[index]) + ", got=" +
                                 std::to_string(actual[index]) + ")");
    }
    std::cout << "  PASS: " << label << ": all " << bytes << " GPU bytes match\n";
}

double median(std::vector<double> samples) {
    if (samples.empty()) throw std::runtime_error("No timing samples");
    std::sort(samples.begin(), samples.end());
    const size_t mid = samples.size() / 2;
    return samples.size() % 2 ? samples[mid] : (samples[mid - 1] + samples[mid]) / 2.0;
}

struct Stats { double med, mean, min, max; };
Stats stats(const std::vector<double>& samples) {
    if (samples.empty()) throw std::runtime_error("Empty timing group");
    const auto mm = std::minmax_element(samples.begin(), samples.end());
    return {median(samples),
            std::accumulate(samples.begin(), samples.end(), 0.0) / samples.size(),
            *mm.first, *mm.second};
}

void write_csv_row(std::ofstream& csv, size_t mib, int cycle, int slot,
                   const char* method, const Timings& t) {
    csv << mib << ',' << cycle << ',' << slot << ',' << method << ',';
    if (std::isfinite(t.pread_ms)) csv << t.pread_ms;
    csv << ',';
    if (std::isfinite(t.h2d_ms)) csv << t.h2d_ms;
    csv << ',' << t.total_ms << '\n';
    if (!csv) throw std::runtime_error("CSV write failed");
}

const char* method_name(int id) {
    switch (id) {
        case 0: return "pread_pageable_H2D";
        case 1: return "pread_pinned_H2D";
        case 2: return "cufile_compat";
        default: throw std::runtime_error("Invalid method ID");
    }
}

void describe(const char* name, const std::vector<double>& total,
              const std::vector<double>& read, const std::vector<double>& copy) {
    const Stats s = stats(total);
    std::cout << "  " << name << ": median " << s.med
              << " ms | mean " << s.mean
              << " ms | min " << s.min
              << " ms | max " << s.max << " ms\n";
    if (!read.empty()) {
        std::cout << "    Median pread " << median(read)
                  << " ms; median H2D+sync " << median(copy) << " ms\n";
    }
}

void benchmark() {
    const char* forced = std::getenv("CUFILE_FORCE_COMPAT_MODE");
    if (!forced || (std::strcmp(forced, "true") != 0 && std::strcmp(forced, "1") != 0)) {
        throw std::runtime_error("Refusing to run without CUFILE_FORCE_COMPAT_MODE=true");
    }
    std::cout << "FIT3143 / native Ubuntu WSL2: pageable vs pinned vs cuFile COMPAT\n"
              << "CPU-staged cuFile only; NOT native GPUDirect Storage DMA.\n"
              << "Input: " << kInputPath << " (64 MiB; OVERWRITTEN)\n"
              << "CSV: " << kCsvPath << " (OVERWRITTEN)\n";

    std::vector<unsigned char> expected(kMaxBytes);
    for (size_t i = 0; i < expected.size(); ++i) {
        expected[i] = static_cast<unsigned char>((i * 131ull + (i >> 8) * 17ull + 29ull) & 255ull);
    }
    make_input(expected);

    Resources resources;
    resources.fd = open(kInputPath, O_RDONLY);
    if (resources.fd < 0) {
        throw std::runtime_error(std::string("open input failed: ") + strerror(errno));
    }

    check_cuda(cudaSetDevice(0), "cudaSetDevice");
    cudaDeviceProp gpu_prop{};
    check_cuda(cudaGetDeviceProperties(&gpu_prop, 0), "cudaGetDeviceProperties");
    check_cuda(cudaMalloc(&resources.gpu, kMaxBytes), "cudaMalloc 64 MiB");
    // Pinned memory is allocated ONCE outside timing. WSL2 has pinned-memory
    // limits; if allocation fails, report failure (do not silently substitute).
    check_cuda(cudaMallocHost(reinterpret_cast<void**>(&resources.pinned), kMaxBytes),
               "cudaMallocHost 64 MiB pinned buffer (WSL pinned allocation limit?)");
    std::cout << "GPU: " << gpu_prop.name << '\n'
              << "Page-locked memory: cudaMallocHost(64 MiB) PASS\n";

    check_cufile(cuFileDriverOpen(), "cuFileDriverOpen");
    resources.driver_open = true;
    std::cout << "cuFileDriverOpen: PASS\n";
    CUfileDescr_t desc{};
    desc.type = CU_FILE_HANDLE_TYPE_OPAQUE_FD;
    desc.handle.fd = resources.fd;
    check_cufile(cuFileHandleRegister(&resources.file_handle, &desc),
                 "cuFileHandleRegister");
    std::cout << "cuFileHandleRegister: PASS\n";

    std::vector<unsigned char> pageable(kMaxBytes);
    std::vector<unsigned char> actual(kMaxBytes);
    std::ofstream csv(kCsvPath, std::ios::trunc);
    if (!csv) throw std::runtime_error("Cannot create CSV in current working directory");
    csv << "size_mib,cycle,slot,method,pread_ms,h2d_sync_ms,total_host_wall_ms\n"
        << std::fixed << std::setprecision(6);
    std::cout << std::fixed << std::setprecision(4);

    // Six permutations of 0=pageable, 1=pinned, 2=cuFile. Each is palindromic
    // over a six-slot cycle, with each method in two positions per cycle.
    const std::array<std::array<int, 3>, 6> permutations{{
        {{0, 1, 2}}, {{0, 2, 1}}, {{1, 0, 2}},
        {{1, 2, 0}}, {{2, 0, 1}}, {{2, 1, 0}}
    }};

    for (size_t mib : {size_t(1), size_t(16), size_t(64)}) {
        const size_t bytes = mib * kMiB;
        std::cout << "\n=== " << mib << " MiB ===\n";
        auto execute = [&](int id) -> Timings {
            if (id == 0) return posix_to_gpu(resources.fd, pageable.data(),
                                               resources.gpu, bytes, "pageable cudaMemcpy");
            if (id == 1) return posix_to_gpu(resources.fd, resources.pinned,
                                               resources.gpu, bytes, "pinned cudaMemcpy");
            return cufile_to_gpu(resources.file_handle, resources.gpu, bytes);
        };
        // Correctness checks are outside measurement and performed before
        // and after each size's warmups/measured runs.
        for (int id = 0; id < 3; ++id) {
            (void)execute(id);
            verify_gpu(method_name(id), expected, actual, resources.gpu, bytes);
        }

        std::array<std::vector<double>, 3> total_times;
        std::array<std::vector<double>, 3> read_times;
        std::array<std::vector<double>, 3> copy_times;

        for (int cycle = -kWarmupCycles; cycle < kMeasuredCycles; ++cycle) {
            // Use a complete six-permutation cycle for warmup and repeat twice
            // for the formal measurements; each method has balanced slot use.
            const auto& p = permutations[static_cast<size_t>(cycle + kWarmupCycles) % 6];
            const std::array<int, 6> order{{p[0], p[1], p[2], p[2], p[1], p[0]}};
            for (int slot = 0; slot < 6; ++slot) {
                const int id = order[static_cast<size_t>(slot)];
                const Timings t = execute(id);
                if (cycle < 0) continue;  // warmups excluded
                write_csv_row(csv, mib, cycle + 1, slot + 1, method_name(id), t);
                total_times[static_cast<size_t>(id)].push_back(t.total_ms);
                if (std::isfinite(t.pread_ms)) {
                    read_times[static_cast<size_t>(id)].push_back(t.pread_ms);
                    copy_times[static_cast<size_t>(id)].push_back(t.h2d_ms);
                }
            }
        }

        for (int id = 0; id < 3; ++id) {
            (void)execute(id);
            std::string label = std::string("post-run ") + method_name(id);
            verify_gpu(label.c_str(), expected, actual, resources.gpu, bytes);
        }

        std::cout << "  Trials per method: " << total_times[0].size() << '\n';
        for (int id = 0; id < 3; ++id) {
            describe(method_name(id), total_times[static_cast<size_t>(id)],
                     read_times[static_cast<size_t>(id)],
                     copy_times[static_cast<size_t>(id)]);
        }
        const double pageable_median = median(total_times[0]);
        const double pinned_median = median(total_times[1]);
        const double cufile_median = median(total_times[2]);
        std::cout << "  Median speed ratios (>1 means numerator method slower):\n"
                  << "    pageable / pinned = " << pageable_median / pinned_median << "x\n"
                  << "    pageable / cuFile = " << pageable_median / cufile_median << "x\n"
                  << "    pinned / cuFile   = " << pinned_median / cufile_median << "x\n";
    }

    csv.flush();
    if (!csv) throw std::runtime_error("CSV flush failed");
    std::cout << "\nPASS: all 3 methods passed pre/post GPU byte-for-byte checks.\n"
              << "CSV: " << kCsvPath << '\n'
              << "LIMITATIONS: WSL2, GeForce RTX GPU, ext4, warm page cache; "
                 "pinned buffer preallocated, CUDA sync included in host timing.\n"
              << "cuFile COMPAT is CPU-staged, NOT native DMA. "
                 "Not a raw SSD throughput measurement.\n";
}
}  // namespace

int main() {
    try {
        benchmark();
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "FAIL: " << ex.what() << '\n';
        return 1;
    }
}
