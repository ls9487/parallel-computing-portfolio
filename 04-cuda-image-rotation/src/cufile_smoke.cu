// FIT3143 Applied #2 — cuFile Compatibility-Mode Smoke Test
// Use case: Verify real cuFileRead() into RTX GPU device memory in a
// Windows/Docker Desktop/WSL2 Linux container; DO NOT infer native GDS DMA.
// Usage:
//   nvcc -std=c++17 -O2 -arch=sm_89 cufile_smoke.cu -lcufile -o cufile_smoke
//   CUFILE_FORCE_COMPAT_MODE=true ./cufile_smoke

#include <cuda_runtime.h>
#include <cufile.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>
#include <fcntl.h>
#include <unistd.h>

static constexpr size_t kBytes = 1024 * 1024;  // 1 MiB
static constexpr const char* kPath = "/work/cufile_input_1MiB.bin";

struct Resources {
    int fd = -1;
    bool driver_open = false;
    CUfileHandle_t fh = nullptr;
    void* dptr = nullptr;
    ~Resources() {
        if (fh) cuFileHandleDeregister(fh);
        if (dptr) cudaFree(dptr);
        if (driver_open) cuFileDriverClose();
        if (fd >= 0) close(fd);
    }
};

static void check_cuda(cudaError_t err, const char* operation) {
    if (err != cudaSuccess) {
        throw std::runtime_error(std::string(operation) + ": " + cudaGetErrorString(err));
    }
}

static void check_cufile(CUfileError_t status, const char* operation) {
    if (status.err != CU_FILE_SUCCESS) {
        throw std::runtime_error(std::string(operation) + ": cuFile error " +
                                 std::to_string(static_cast<int>(status.err)) +
                                 ", CUDA error " +
                                 std::to_string(static_cast<int>(status.cu_err)));
    }
}

int main() {
    std::printf("FIT3143 cuFile Compatibility-Mode Smoke Test (NOT direct GDS DMA)\n");
    const char* compat = std::getenv("CUFILE_FORCE_COMPAT_MODE");
    std::printf("CUFILE_FORCE_COMPAT_MODE=%s\n", compat ? compat : "<unset>");
    if (!compat || (std::strcmp(compat, "true") != 0 && std::strcmp(compat, "1") != 0)) {
        std::fprintf(stderr, "ERROR: Set CUFILE_FORCE_COMPAT_MODE=true before running.\n");
        return 2;
    }

    Resources r;
    try {
        std::vector<unsigned char> expected(kBytes);
        for (size_t i = 0; i < kBytes; ++i) {
            expected[i] = static_cast<unsigned char>((i * 131u + (i >> 8) * 17u + 29u) & 0xffu);
        }

        {
            std::ofstream output(kPath, std::ios::binary | std::ios::trunc);
            if (!output) throw std::runtime_error("Cannot create input file in /work");
            output.write(reinterpret_cast<const char*>(expected.data()),
                         static_cast<std::streamsize>(expected.size()));
            output.close();
            if (!output) throw std::runtime_error("Failed to write complete input file");
        }
        std::printf("Generated %zu bytes in %s\n", kBytes, kPath);

        r.fd = open(kPath, O_RDONLY);  // POSIX file descriptor; compatibility mode forced.
        if (r.fd < 0) {
            throw std::runtime_error(std::string("open: ") + std::strerror(errno));
        }

        check_cuda(cudaSetDevice(0), "cudaSetDevice");
        check_cuda(cudaMalloc(&r.dptr, kBytes), "cudaMalloc");
        check_cuda(cudaMemset(r.dptr, 0, kBytes), "cudaMemset");
        std::printf("cudaMalloc: %zu bytes of GPU device memory allocated\n", kBytes);

        check_cufile(cuFileDriverOpen(), "cuFileDriverOpen");
        r.driver_open = true;
        std::printf("cuFileDriverOpen: PASS\n");

        CUfileDescr_t description{};
        description.type = CU_FILE_HANDLE_TYPE_OPAQUE_FD;
        description.handle.fd = r.fd;
        check_cufile(cuFileHandleRegister(&r.fh, &description), "cuFileHandleRegister");
        std::printf("cuFileHandleRegister: PASS\n");

        // Unregistered GPU buffer: cuFile handles its own internal buffering where needed.
        // Do not use this smoke test as a performance benchmark.
        const ssize_t received = cuFileRead(r.fh, r.dptr, kBytes, 0, 0);
        std::printf("cuFileRead returned: %zd bytes\n", received);
        if (received < 0) {
            throw std::runtime_error("cuFileRead failed: negative return " + std::to_string(received));
        }
        if (static_cast<size_t>(received) != kBytes) {
            throw std::runtime_error("cuFileRead was short: expected " +
                                     std::to_string(kBytes) + " bytes");
        }

        std::vector<unsigned char> actual(kBytes);
        check_cuda(cudaMemcpy(actual.data(), r.dptr, kBytes, cudaMemcpyDeviceToHost),
                   "cudaMemcpy(DeviceToHost)");
        for (size_t i = 0; i < kBytes; ++i) {
            if (actual[i] != expected[i]) {
                throw std::runtime_error("Data mismatch at byte " + std::to_string(i) +
                                         ": expected " + std::to_string(expected[i]) +
                                         ", got " + std::to_string(actual[i]));
            }
        }
        std::printf("PASS: cuFileRead read %zu bytes into GPU memory; all bytes matched.\n", kBytes);
        std::printf("MODE: cuFile forced compatibility path (CPU-staged), NOT native GDS DMA.\n");
        std::printf("LIMITATIONS: WSL2, GeForce RTX 4050, Docker ext4 volume; no performance claim.\n");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL: %s\n", e.what());
        std::fprintf(stderr, "An API/platform failure is useful feasibility evidence; ");
        std::fprintf(stderr, "do not report a GDS speedup.\n");
        return 1;
    }
}
