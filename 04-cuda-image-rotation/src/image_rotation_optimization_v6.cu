// FIT3143 Applied #2 -- v6 OPTIONAL CUDA optimisation feasibility test.
// Reuses the previously validated v5 rotation algorithm verbatim by including
// its translation unit with a renamed original main(). Compile THIS file only.
// Comparison: pageable+synchronous vs pre-pinned+synchronous vs pre-pinned
// and 2 non-default streams across independent image rotations.
// Timed quantity = wall-clock batch of [H2D + kernel + D2H] for 16 frames.
// Host pinned allocation, initial pageable-to-pinned staging, generation,
// validation, and file I/O are EXCLUDED from the timed batch in all cases.
// This models long-lived pinned application buffers, NOT full disk-to-disk time.
// For independent frames two streams may overlap; a single dependent frame
// within one stream still runs H2D -> kernel -> D2H sequentially.
// NO CLAIMS OF OPTIMISATION SPEEDUP UNTIL GPU RESULTS ARE MEASURED AND VERIFIED.
// Build: nvcc -std=c++17 -O2 -arch=sm_89 image_rotation_optimization_v6.cu -o image_rotation_optimization_v6.exe

#include <array>
#include <cstring>
#include <memory>
#define main v5_original_main_unused
#include "image_rotation_transfer_probe_v5.cu"
#undef main

struct PinnedBuffer {
    unsigned char* p = nullptr;
    size_t bytes;
    explicit PinnedBuffer(size_t n): bytes(n) {
        CUDA_CHECK(cudaMallocHost(reinterpret_cast<void**>(&p),n));
    }
    ~PinnedBuffer() { if(p) cudaFreeHost(p); }
    PinnedBuffer(const PinnedBuffer&)=delete;
    PinnedBuffer& operator=(const PinnedBuffer&)=delete;
};

struct AsyncSlot {
    cudaStream_t stream = nullptr;
    DeviceBuffer dIn,dOut;
    PinnedBuffer hIn,hOut;
    AsyncSlot(size_t inBytes,size_t outBytes,const unsigned char* initialData):
        dIn(inBytes),dOut(outBytes),hIn(inBytes),hOut(outBytes) {
        std::memcpy(hIn.p,initialData,inBytes);
        CUDA_CHECK(cudaStreamCreateWithFlags(&stream,cudaStreamNonBlocking));
    }
    ~AsyncSlot(){
        if(stream){cudaStreamSynchronize(stream);cudaStreamDestroy(stream);}
    }
    AsyncSlot(const AsyncSlot&)=delete;
    AsyncSlot& operator=(const AsyncSlot&)=delete;
};

struct Measure {
    std::string label;
    std::vector<double> trials;
};

static int maxPixelDifference(const unsigned char* first,
                              const unsigned char* second,size_t n) {
    int maxd=0;
    for(size_t i=0;i<n;++i)
        maxd=std::max(maxd,std::abs(int(first[i])-int(second[i])));
    return maxd;
}

int main(int argc,char** argv) {
    try {
        // Standard v5 arguments apply. --csv stores PER-BATCH timing records.
        // --raw-csv stores the per-mode summary in this OPTIONAL v6 program.
        Options o=arguments(argc,argv);
        CUDA_CHECK(cudaSetDevice(0));
        cudaDeviceProp prop{};
        CUDA_CHECK(cudaGetDeviceProperties(&prop,0));
        if(o.bx>prop.maxThreadsDim[0]||o.by>prop.maxThreadsDim[1]||
           static_cast<long long>(o.bx)*o.by>prop.maxThreadsPerBlock)
            throw std::runtime_error("Invalid CUDA block dimensions");
        const Image input = o.input.empty()?syntheticImage(o.w,o.h):loadBmp(o.input);
        const Geometry g = geometry(input.w,input.h,o.angle);
        const size_t inBytes=input.rgb.size(),outBytes=rgbBytes(g.outW,g.outH);
        const int batchFrames=16;
        Image cpu{g.outW,g.outH,std::vector<unsigned char>(outBytes)};
        Image pageableOut{g.outW,g.outH,std::vector<unsigned char>(outBytes)};
        rotateCpu(input,cpu,g); // correctness reference, outside timed region

        DeviceBuffer dPageIn(inBytes),dPageOut(outBytes);
        DeviceBuffer dPinIn(inBytes),dPinOut(outBytes);
        PinnedBuffer pinnedIn(inBytes),pinnedOut(outBytes);
        std::memcpy(pinnedIn.p,input.rgb.data(),inBytes); // pre-staging excludes timing
        AsyncSlot slot0(inBytes,outBytes,input.rgb.data());
        AsyncSlot slot1(inBytes,outBytes,input.rgb.data());
        std::array<AsyncSlot*,2> slots{{&slot0,&slot1}};
        dim3 block(static_cast<unsigned>(o.bx),static_cast<unsigned>(o.by));
        dim3 grid(static_cast<unsigned>((g.outW+o.bx-1)/o.bx),
                  static_cast<unsigned>((g.outH+o.by-1)/o.by));

        auto kernel=[&](unsigned char* dIn,unsigned char* dOut,cudaStream_t stream){
            rotateCuda<<<grid,block,0,stream>>>(dIn,dOut,input.w,input.h,
                             g.outW,g.outH,g.c,g.s);
            CUDA_CHECK(cudaGetLastError());
        };
        using Clock=std::chrono::steady_clock;
        auto benchmarkMode=[&](int mode)->double {
            CUDA_CHECK(cudaDeviceSynchronize());
            auto start=Clock::now();
            if(mode==0) { // Pageable host memory; fully synchronized single stream
                for(int i=0;i<batchFrames;i++) {
                    CUDA_CHECK(cudaMemcpy(dPageIn.p,input.rgb.data(),inBytes,cudaMemcpyHostToDevice));
                    CUDA_CHECK(cudaDeviceSynchronize());
                    kernel(dPageIn.p,dPageOut.p,static_cast<cudaStream_t>(0));
                    CUDA_CHECK(cudaDeviceSynchronize());
                    CUDA_CHECK(cudaMemcpy(pageableOut.rgb.data(),dPageOut.p,outBytes,cudaMemcpyDeviceToHost));
                    CUDA_CHECK(cudaDeviceSynchronize());
                }
            } else if(mode==1) { // Pre-pinned; same synchronous pipeline
                for(int i=0;i<batchFrames;i++) {
                    CUDA_CHECK(cudaMemcpy(dPinIn.p,pinnedIn.p,inBytes,cudaMemcpyHostToDevice));
                    CUDA_CHECK(cudaDeviceSynchronize());
                    kernel(dPinIn.p,dPinOut.p,static_cast<cudaStream_t>(0));
                    CUDA_CHECK(cudaDeviceSynchronize());
                    CUDA_CHECK(cudaMemcpy(pinnedOut.p,dPinOut.p,outBytes,cudaMemcpyDeviceToHost));
                    CUDA_CHECK(cudaDeviceSynchronize());
                }
            } else { // Two pre-pinned slots and independent stream pipelines
                for(int i=0;i<batchFrames;i++) {
                    AsyncSlot& slot=*slots[static_cast<size_t>(i)%2];
                    if(i>=2) CUDA_CHECK(cudaStreamSynchronize(slot.stream));
                    CUDA_CHECK(cudaMemcpyAsync(slot.dIn.p,slot.hIn.p,inBytes,
                               cudaMemcpyHostToDevice,slot.stream));
                    kernel(slot.dIn.p,slot.dOut.p,slot.stream);
                    CUDA_CHECK(cudaMemcpyAsync(slot.hOut.p,slot.dOut.p,outBytes,
                               cudaMemcpyDeviceToHost,slot.stream));
                }
                CUDA_CHECK(cudaStreamSynchronize(slot0.stream));
                CUDA_CHECK(cudaStreamSynchronize(slot1.stream));
            }
            auto end=Clock::now();
            return std::chrono::duration<double,std::milli>(end-start).count();
        };

        std::array<Measure,3> modes{{
            {"Pageable synchronous",{}},
            {"Pre-pinned synchronous",{}},
            {"Pre-pinned 2-stream batch",{}}
        }};
        std::cout<<"v6 OPTIONAL optimisation feasibility benchmark (NOT previous formal dataset)\n"
                 <<"GPU: "<<prop.name<<", asyncEngineCount="<<prop.asyncEngineCount<<'\n'
                 <<"Input: "<<input.w<<'x'<<input.h<<" -> expanded: "<<g.outW<<'x'<<g.outH
                 <<", rotation: "<<o.angle<<" degrees\n"
                 <<"Block: ("<<o.bx<<','<<o.by<<"), batch: "<<batchFrames
                 <<" independent repeated frames, warmups: "<<o.warmup
                 <<", repetitions per mode: "<<o.repeats<<'\n'
                 <<"Pinned input pre-staging, buffer allocation and disk I/O EXCLUDED.\n";
        // Warm up all variants rather than warming only one mode.
        for(int w=0;w<o.warmup;w++)
            for(int m=0;m<3;m++) (void)benchmarkMode(m);
        // Rotate order across repetitions to moderate run-order effects.
        const std::array<std::array<int,3>,3> schedules{{
            {{0,1,2}},{{2,1,0}},{{1,0,2}}
        }};
        struct Row {int rep,mode;double ms;};
        std::vector<Row> raw;
        raw.reserve(static_cast<size_t>(o.repeats)*3);
        for(int r=0;r<o.repeats;r++) {
            for(int mode : schedules[static_cast<size_t>(r)%3]) {
                const double batchMs=benchmarkMode(mode);
                modes[mode].trials.push_back(batchMs);
                raw.push_back({r+1,mode,batchMs});
            }
        }
        CUDA_CHECK(cudaDeviceSynchronize());
        const int pageDiff=maxPixelDifference(cpu.rgb.data(),pageableOut.rgb.data(),outBytes);
        const int pinnedDiff=maxPixelDifference(cpu.rgb.data(),pinnedOut.p,outBytes);
        const int async0Diff=maxPixelDifference(cpu.rgb.data(),slot0.hOut.p,outBytes);
        const int async1Diff=maxPixelDifference(cpu.rgb.data(),slot1.hOut.p,outBytes);
        const int maxDiff=std::max(std::max(pageDiff,pinnedDiff),std::max(async0Diff,async1Diff));
        std::cout<<"Correctness max RGB difference: pageable="<<pageDiff
                 <<", pinned="<<pinnedDiff<<", stream0="<<async0Diff
                 <<", stream1="<<async1Diff<<'\n';
        if(maxDiff>1) throw std::runtime_error("Correctness FAIL (difference > 1)");
        for(const auto& m:modes) {
            Summary st=stats(m.trials);
            std::cout<<std::left<<std::setw(32)<<m.label
                     <<" batch mean="<<std::fixed<<std::setprecision(5)<<st.mean
                     <<" ms; per image="<<st.mean/batchFrames
                     <<" ms; throughput="<<1000.*batchFrames/st.mean
                     <<" images/s; stddev="<<st.stdev<<" ms\n";
        }
        const double baseline=stats(modes[0].trials).mean;
        for(int m=1;m<3;m++)
            std::cout<<"Relative throughput: "<<modes[m].label<<" / pageable = "
                     <<baseline/stats(modes[m].trials).mean<<"x\n";
        if(!o.csv.empty()) {
            std::ofstream out(o.csv,std::ios::out);
            if(!out)throw std::runtime_error("Unable to write v6 raw CSV");
            out<<"input_resolution,block,angle_deg,batch_frames,rep,mode,batch_ms,ms_per_image,images_per_s\n";
            for(const Row& row:raw)
                out<<input.w<<'x'<<input.h<<','<<o.bx<<'x'<<o.by<<','<<o.angle<<','
                   <<batchFrames<<','<<row.rep<<','<<'"'<<modes[row.mode].label<<'"'<<','
                   <<std::setprecision(12)<<row.ms<<','<<row.ms/batchFrames<<','
                   <<1000.*batchFrames/row.ms<<'\n';
        }
        if(!o.rawCsv.empty()) {
            std::ofstream out(o.rawCsv,std::ios::out);
            if(!out)throw std::runtime_error("Unable to write v6 summary CSV");
            out<<"input_resolution,block,angle_deg,batch_frames,mode,repetitions,mean_batch_ms,median_batch_ms,stddev_batch_ms,throughput_images_s,speedup_vs_pageable,max_rgb_difference\n";
            for(int mode=0;mode<3;mode++){
                const Summary st=stats(modes[mode].trials);
                out<<input.w<<'x'<<input.h<<','<<o.bx<<'x'<<o.by<<','<<o.angle<<','
                   <<batchFrames<<','<<'"'<<modes[mode].label<<'"'<<','<<o.repeats<<','
                   <<std::setprecision(12)<<st.mean<<','<<st.median<<','<<st.stdev<<','
                   <<1000.*batchFrames/st.mean<<','<<baseline/st.mean<<','<<maxDiff<<'\n';
            }
        }
        std::cout<<"PASS: all three modes match serial CPU reference within +/-1 RGB.\n"
                 <<"CAUTION: stream overlap is only POSSIBLE, not proven by this timing alone.\n";
        return 0;
    } catch(const std::exception& err) {
        std::cerr<<"ERROR: "<<err.what()<<'\n';
        return 1;
    }
}
