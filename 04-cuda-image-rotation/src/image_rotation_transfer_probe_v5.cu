// FIT3143 Applied #2 - Diagnostic transfer-stage timing v5.
// Preserve the validated v3 Expanded Canvas + Inverse Mapping + Bilinear kernel.
// This is a NEW measurement protocol, not directly interchangeable with v4.
// Host wall clock measures three deliberately synchronized, NON-OVERLAPPING stages:
// H2D memcpy + device sync | kernel launch + event sync | D2H memcpy + device sync.
// CUDA events separately measure the kernel's device execution time.
// Copy stages include pageable host staging/driver/synchronization effects,
// therefore are NOT pure PCIe bandwidth measurements.
// File I/O / allocations excluded from all reported timings.
// Source must be compiled and validated on the user's RTX 4050.
// FIT3143 Applied #2 | Expanded Canvas + Bilinear Interpolation | CPU vs CUDA.
// Windows: x64 Native Tools Command Prompt for VS 2022, CUDA 13.0, RTX 4050
// Build: nvcc -std=c++17 -O2 -arch=sm_89 image_rotation_transfer_probe_v5.cu -o image_rotation_transfer_probe_v5.exe
// Files: uncompressed 24-bit BMP input/output; built-in synthetic images if no input specified.
// Staged timings exclude image loading/saving and allocations; includes explicit synchronization.
#include <cuda_runtime.h>
#include <algorithm>
#include <cstdio>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <string>
#include <vector>

#define CUDA_CHECK(call) do { cudaError_t e_=(call); if(e_!=cudaSuccess) \
    throw std::runtime_error(std::string(#call)+": "+cudaGetErrorString(e_)); } while(0)

struct Image { int w=0,h=0; std::vector<unsigned char> rgb; };
struct Options {
    int w=1920,h=1080,bx=16,by=16,warmup=3,repeats=10;
    double angle=37.;
    std::string input,output="rotated_gpu.bmp",csv,rawCsv;
};
static int positiveInt(const std::string& s,int low,int high) {
    size_t end=0; long long v=std::stoll(s,&end);
    if(end!=s.size() || v<low || v>high) throw std::runtime_error("Invalid integer: "+s);
    return static_cast<int>(v);
}
static void help(const char* name) {
    std::cout<<"Usage: "<<name<<" [--input image.bmp | --width N --height N]"
        " [--angle degrees] [--block-x N --block-y N] [--warmup N --repeats N]"
        " [--out image.bmp] [--csv results.csv] [--raw-csv trials.csv]\n";
}
static Options arguments(int argc,char** argv) {
    Options o;
    for(int i=1;i<argc;i++) {
        std::string k=argv[i];
        if(k=="--help"||k=="-h") {help(argv[0]);std::exit(0);}
        if(i+1>=argc) throw std::runtime_error("Missing value for "+k);
        std::string v=argv[++i];
        if(k=="--width") o.w=positiveInt(v,1,16384);
        else if(k=="--height") o.h=positiveInt(v,1,16384);
        else if(k=="--block-x") o.bx=positiveInt(v,1,1024);
        else if(k=="--block-y") o.by=positiveInt(v,1,1024);
        else if(k=="--warmup") o.warmup=positiveInt(v,0,100);
        else if(k=="--repeats") o.repeats=positiveInt(v,1,1000);
        else if(k=="--input") o.input=v;
        else if(k=="--out") o.output=v;
        else if(k=="--csv") o.csv=v;
        else if(k=="--raw-csv") o.rawCsv=v;
        else if(k=="--angle") {size_t end=0;o.angle=std::stod(v,&end);
            if(end!=v.size()||!std::isfinite(o.angle)||std::abs(o.angle)>1.e6)
                throw std::runtime_error("Invalid angle");}
        else throw std::runtime_error("Unknown option: "+k);
    }
    if(static_cast<long long>(o.bx)*o.by>1024)
        throw std::runtime_error("Threads per block must not exceed 1024");
    return o;
}
static size_t rgbBytes(int w,int h) {
    if(w<=0||h<=0) throw std::runtime_error("Invalid dimensions");
    uint64_t n=static_cast<uint64_t>(w)*h*3;
    if(n>1024ull*1024ull*1024ull) throw std::runtime_error("1 GiB RGB buffer safety limit exceeded");
    return static_cast<size_t>(n);
}
static uint16_t rd16(std::istream& f) {
    unsigned char b[2];if(!f.read((char*)b,2))throw std::runtime_error("Truncated BMP");
    return static_cast<uint16_t>(b[0]|(static_cast<unsigned>(b[1])<<8));
}
static uint32_t rd32(std::istream& f) {
    unsigned char b[4];if(!f.read((char*)b,4))throw std::runtime_error("Truncated BMP");
    return uint32_t(b[0])|(uint32_t(b[1])<<8)|(uint32_t(b[2])<<16)|(uint32_t(b[3])<<24);
}
static void wr16(std::ostream& f,uint16_t v) {
    unsigned char b[2]={static_cast<unsigned char>(v),static_cast<unsigned char>(v>>8)};
    f.write((char*)b,2);
}
static void wr32(std::ostream& f,uint32_t v) {
    unsigned char b[4]={static_cast<unsigned char>(v),static_cast<unsigned char>(v>>8),
        static_cast<unsigned char>(v>>16),static_cast<unsigned char>(v>>24)};
    f.write((char*)b,4);
}
static Image loadBmp(const std::string& path) {
    std::ifstream f(path,std::ios::binary);if(!f)throw std::runtime_error("Cannot open "+path);
    if(rd16(f)!=0x4D42)throw std::runtime_error("Not a BMP file");
    (void)rd32(f);(void)rd16(f);(void)rd16(f);uint32_t offset=rd32(f);
    if(rd32(f)<40)throw std::runtime_error("BMP header too small");
    int w=static_cast<int32_t>(rd32(f)),sh=static_cast<int32_t>(rd32(f));
    if(w<1||w>16384||sh==0||sh< -16384||sh>16384)
        throw std::runtime_error("Unsupported BMP dimensions");
    if(rd16(f)!=1||rd16(f)!=24||rd32(f)!=0)
        throw std::runtime_error("Only uncompressed 24-bit BMP supported");
    int h=std::abs(sh);Image im{w,h,std::vector<unsigned char>(rgbBytes(w,h))};
    size_t stride=(static_cast<size_t>(w)*3+3)&~size_t(3);
    std::vector<unsigned char> row(stride);f.seekg(offset);
    if(!f)throw std::runtime_error("Bad BMP pixel offset");
    for(int r=0;r<h;r++) {
        if(!f.read((char*)row.data(),static_cast<std::streamsize>(stride)))
            throw std::runtime_error("Truncated BMP pixel data");
        int y=sh>0?h-1-r:r;
        for(int x=0;x<w;x++) {
            size_t i=(static_cast<size_t>(y)*w+x)*3,j=static_cast<size_t>(x)*3;
            im.rgb[i]=row[j+2];im.rgb[i+1]=row[j+1];im.rgb[i+2]=row[j];
        }
    }
    return im;
}
static void saveBmp(const std::string& path,const Image& im) {
    uint64_t stride=(static_cast<uint64_t>(im.w)*3+3)&~uint64_t(3);
    uint64_t size=stride*im.h+54;if(size>UINT32_MAX)throw std::runtime_error("BMP >4 GiB");
    std::ofstream f(path,std::ios::binary);if(!f)throw std::runtime_error("Cannot create "+path);
    wr16(f,0x4D42);wr32(f,static_cast<uint32_t>(size));wr16(f,0);wr16(f,0);wr32(f,54);
    wr32(f,40);wr32(f,im.w);wr32(f,im.h);wr16(f,1);wr16(f,24);wr32(f,0);
    wr32(f,static_cast<uint32_t>(stride*im.h));wr32(f,2835);wr32(f,2835);wr32(f,0);wr32(f,0);
    std::vector<unsigned char> row(static_cast<size_t>(stride),0);
    for(int y=im.h-1;y>=0;y--) {
        for(int x=0;x<im.w;x++) {
            size_t i=(static_cast<size_t>(y)*im.w+x)*3,j=static_cast<size_t>(x)*3;
            row[j]=im.rgb[i+2];row[j+1]=im.rgb[i+1];row[j+2]=im.rgb[i];
        }
        f.write((char*)row.data(),static_cast<std::streamsize>(stride));
    }
    if(!f)throw std::runtime_error("BMP writing failed");
}
static Image syntheticImage(int w,int h) {
    Image im{w,h,std::vector<unsigned char>(rgbBytes(w,h))};
    for(int y=0;y<h;y++)for(int x=0;x<w;x++) {
        float fx=float(x)/std::max(1,w-1),fy=float(y)/std::max(1,h-1);
        float cx=fx-.5f,cy=fy-.5f;
        bool ring=std::abs(cx*cx+cy*cy-.09f)<.003f;
        bool cross=(std::abs(cx)<.003f||std::abs(cy)<.003f);
        size_t i=(static_cast<size_t>(y)*w+x)*3;
        im.rgb[i]=ring?255:static_cast<unsigned char>(255*fx);
        im.rgb[i+1]=cross?255:static_cast<unsigned char>(255*fy);
        im.rgb[i+2]=((x/32+y/32)%2)?210:30;
    }
    return im;
}
struct Geometry {int outW,outH;float c,s;};
static Geometry geometry(int w,int h,double degrees) {
    constexpr double pi=3.14159265358979323846;
    double rad=std::remainder(degrees,360.0)*pi/180.;
    double c=std::cos(rad),s=std::sin(rad);
    // Snap quadrantal angles to avoid floating rounding affecting ceil().
    if(std::abs(c)<1e-12) c=0.;
    if(std::abs(s)<1e-12) s=0.;
    if(std::abs(c-1.)<1e-12) c=1.;
    if(std::abs(c+1.)<1e-12) c=-1.;
    if(std::abs(s-1.)<1e-12) s=1.;
    if(std::abs(s+1.)<1e-12) s=-1.;
    double ow=std::abs(c)*w+std::abs(s)*h;
    double oh=std::abs(s)*w+std::abs(c)*h;
    int outW=std::max(1,static_cast<int>(std::ceil(ow-1e-10)));
    int outH=std::max(1,static_cast<int>(std::ceil(oh-1e-10)));
    (void)rgbBytes(outW,outH);
    return {outW,outH,static_cast<float>(c),static_cast<float>(s)};
}
// Output-centre inverse mapping, positive angle rotates visually CCW.
// Pixel indices refer to centres; physical input/output rectangles use pixel edges.
__host__ __device__ static inline void sourceXY(int ox,int oy,int inW,int inH,
    int outW,int outH,float c,float s,float& sx,float& sy) {
    float dx=float(ox)+.5f-float(outW)*.5f;
    float dy=float(oy)+.5f-float(outH)*.5f;
    sx=c*dx-s*dy+float(inW)*.5f-.5f;
    sy=s*dx+c*dy+float(inH)*.5f-.5f;
}
// Border policy: black outside pixel-edge bounds, clamp at edge pixel centres.
__host__ __device__ static inline unsigned char sample(const unsigned char* src,
    int w,int h,float sx,float sy,int ch) {
    if(sx<-.5f||sy<-.5f||sx>float(w)-.5f||sy>float(h)-.5f)return 0;
    sx=fminf(fmaxf(sx,0.f),float(w-1));
    sy=fminf(fmaxf(sy,0.f),float(h-1));
    int x0=int(floorf(sx)),y0=int(floorf(sy));
    int x1=x0<w-1?x0+1:x0,y1=y0<h-1?y0+1:y0;
    float tx=sx-float(x0),ty=sy-float(y0);
    size_t a=(static_cast<size_t>(y0)*w+x0)*3+ch;
    size_t b=(static_cast<size_t>(y0)*w+x1)*3+ch;
    size_t c=(static_cast<size_t>(y1)*w+x0)*3+ch;
    size_t d=(static_cast<size_t>(y1)*w+x1)*3+ch;
    float top=float(src[a])+(float(src[b])-float(src[a]))*tx;
    float bottom=float(src[c])+(float(src[d])-float(src[c]))*tx;
    int result=int(floorf(top+(bottom-top)*ty+.5f));
    return static_cast<unsigned char>(result<0?0:(result>255?255:result));
}
static void rotateCpu(const Image& src,Image& dst,const Geometry& g) {
    for(int y=0;y<g.outH;y++)for(int x=0;x<g.outW;x++) {
        float sx,sy;sourceXY(x,y,src.w,src.h,g.outW,g.outH,g.c,g.s,sx,sy);
        size_t k=(static_cast<size_t>(y)*g.outW+x)*3;
        for(int ch=0;ch<3;ch++)dst.rgb[k+ch]=sample(src.rgb.data(),src.w,src.h,sx,sy,ch);
    }
}
__global__ void rotateCuda(const unsigned char* src,unsigned char* dst,
    int inW,int inH,int outW,int outH,float c,float s) {
    int x=int(blockIdx.x*blockDim.x+threadIdx.x);
    int y=int(blockIdx.y*blockDim.y+threadIdx.y);
    if(x>=outW||y>=outH)return;
    float sx,sy;sourceXY(x,y,inW,inH,outW,outH,c,s,sx,sy);
    size_t k=(static_cast<size_t>(y)*outW+x)*3;
    for(int ch=0;ch<3;ch++)dst[k+ch]=sample(src,inW,inH,sx,sy,ch);
}
struct DeviceBuffer {
    unsigned char* p=nullptr;
    explicit DeviceBuffer(size_t n) {CUDA_CHECK(cudaMalloc(reinterpret_cast<void**>(&p),n));}
    ~DeviceBuffer() {if(p)cudaFree(p);}
    DeviceBuffer(const DeviceBuffer&)=delete;DeviceBuffer& operator=(const DeviceBuffer&)=delete;
};
struct Events {
    cudaEvent_t start=nullptr,stop=nullptr;
    Events(){CUDA_CHECK(cudaEventCreate(&start));CUDA_CHECK(cudaEventCreate(&stop));}
    ~Events(){if(start)cudaEventDestroy(start);if(stop)cudaEventDestroy(stop);}
};
struct Summary {double mean=0,median=0,stdev=0,min=0,max=0;};
static Summary stats(std::vector<double> v) {
    if(v.empty())throw std::runtime_error("No timing data");
    Summary s;s.mean=std::accumulate(v.begin(),v.end(),0.)/v.size();
    s.min=*std::min_element(v.begin(),v.end());s.max=*std::max_element(v.begin(),v.end());
    for(double t:v)s.stdev+=(t-s.mean)*(t-s.mean);
    s.stdev=std::sqrt(s.stdev/v.size());std::sort(v.begin(),v.end());
    s.median=v.size()%2?v[v.size()/2]:(v[v.size()/2-1]+v[v.size()/2])*.5;
    return s;
}
static void printStats(const char* label,const Summary& s) {
    std::cout<<std::left<<std::setw(30)<<label<<std::right<<" mean="
        <<std::fixed<<std::setprecision(4)<<s.mean<<" ms; median="<<s.median
        <<" ms; stddev="<<s.stdev<<" ms\n";
}

struct StageTiming {
    double h2dMs=0, kernelStageMs=0, d2hMs=0, totalMs=0, deviceKernelMs=0;
};
static double msBetween(std::chrono::steady_clock::time_point a,
                        std::chrono::steady_clock::time_point b) {
    return std::chrono::duration<double,std::milli>(b-a).count();
}
static void appendProbeCsv(const std::string& path,const cudaDeviceProp& prop,
    const Options& o,const Image& src,const Geometry& g,
    const std::vector<StageTiming>& trial,int maxDiff,uint64_t failCount)
{
    if(path.empty())return;
    std::ofstream f(path,std::ios::out);
    if(!f)throw std::runtime_error("Cannot create summary CSV "+path);
    f<<"gpu,input_width,input_height,output_width,output_height,angle_deg,block_x,block_y,"
       "gpu_warmups,repeats,h2d_bytes,d2h_bytes,"
       "h2d_stage_mean_ms,h2d_stage_median_ms,h2d_stage_sd_ms,"
       "kernel_stage_mean_ms,kernel_stage_median_ms,kernel_stage_sd_ms,"
       "d2h_stage_mean_ms,d2h_stage_median_ms,d2h_stage_sd_ms,"
       "total_pipeline_mean_ms,total_pipeline_median_ms,total_pipeline_sd_ms,"
       "device_kernel_mean_ms,device_kernel_median_ms,device_kernel_sd_ms,"
       "h2d_share_pct,kernel_stage_share_pct,d2h_share_pct,device_kernel_share_pct,"
       "max_channel_diff,channels_diff_gt1\n";
    std::vector<double> h,k,d,t,e;
    for(const auto& x:trial){h.push_back(x.h2dMs);k.push_back(x.kernelStageMs);
        d.push_back(x.d2hMs);t.push_back(x.totalMs);e.push_back(x.deviceKernelMs);}
    Summary hs=stats(h),ks=stats(k),ds=stats(d),ts=stats(t),es=stats(e);
    f<<'"'<<prop.name<<"\","<<src.w<<','<<src.h<<','<<g.outW<<','<<g.outH<<','
     <<o.angle<<','<<o.bx<<','<<o.by<<','<<o.warmup<<','<<o.repeats<<','
     <<src.rgb.size()<<','<<rgbBytes(g.outW,g.outH)<<','<<std::setprecision(12)
     <<hs.mean<<','<<hs.median<<','<<hs.stdev<<','
     <<ks.mean<<','<<ks.median<<','<<ks.stdev<<','
     <<ds.mean<<','<<ds.median<<','<<ds.stdev<<','
     <<ts.mean<<','<<ts.median<<','<<ts.stdev<<','
     <<es.mean<<','<<es.median<<','<<es.stdev<<','
     <<100.*hs.mean/ts.mean<<','<<100.*ks.mean/ts.mean<<','
     <<100.*ds.mean/ts.mean<<','<<100.*es.mean/ts.mean<<','
     <<maxDiff<<','<<failCount<<'\n';
    if(!f)throw std::runtime_error("Failed writing summary CSV");
}
static void appendProbeRaw(const std::string& path,const Options& o,const Image& input,
                           const std::vector<StageTiming>& trial) {
    if(path.empty())return;
    std::ofstream f(path,std::ios::out);
    if(!f)throw std::runtime_error("Cannot create raw CSV "+path);
    f<<"input_width,input_height,angle_deg,block_x,block_y,iteration,"
       "h2d_stage_ms,kernel_stage_ms,d2h_stage_ms,pipeline_ms,device_kernel_ms,"
       "component_sum_minus_total_ms\n";
    for(size_t i=0;i<trial.size();++i){const auto& x=trial[i];
        f<<input.w<<','<<input.h<<','<<o.angle<<','<<o.bx<<','<<o.by<<','<<(i+1)<<','
         <<std::setprecision(12)<<x.h2dMs<<','<<x.kernelStageMs<<','<<x.d2hMs<<','
         <<x.totalMs<<','<<x.deviceKernelMs<<','
         <<(x.h2dMs+x.kernelStageMs+x.d2hMs-x.totalMs)<<'\n';
    }
    if(!f)throw std::runtime_error("Failed writing raw CSV");
}
int main(int argc,char** argv) {
  try {
    Options o=arguments(argc,argv);
    CUDA_CHECK(cudaSetDevice(0));
    cudaDeviceProp prop{};CUDA_CHECK(cudaGetDeviceProperties(&prop,0));
    if(o.bx>prop.maxThreadsDim[0]||o.by>prop.maxThreadsDim[1]||
       static_cast<long long>(o.bx)*o.by>prop.maxThreadsPerBlock)
        throw std::runtime_error("Invalid CUDA block dimensions");
    Image input=o.input.empty()?syntheticImage(o.w,o.h):loadBmp(o.input);
    Geometry g=geometry(input.w,input.h,o.angle);
    Image cpu{g.outW,g.outH,std::vector<unsigned char>(rgbBytes(g.outW,g.outH))};
    Image gpu{g.outW,g.outH,std::vector<unsigned char>(rgbBytes(g.outW,g.outH))};
    DeviceBuffer dIn(input.rgb.size()),dOut(gpu.rgb.size());
    dim3 block(o.bx,o.by);
    dim3 grid((g.outW+o.bx-1)/o.bx,(g.outH+o.by-1)/o.by);
    auto launch=[&](){rotateCuda<<<grid,block>>>(dIn.p,dOut.p,input.w,input.h,
        g.outW,g.outH,g.c,g.s);CUDA_CHECK(cudaGetLastError());};
    Events ev;
    // Explicit sync boundaries make stage wall-clock times additive.
    // Kernel staging includes event record, host launch and wait, while
    // CUDA event duration is just the GPU kernel device execution interval.
    auto probe=[&]() -> StageTiming {
        using Clock=std::chrono::steady_clock;
        auto t0=Clock::now();
        CUDA_CHECK(cudaMemcpy(dIn.p,input.rgb.data(),input.rgb.size(),cudaMemcpyHostToDevice));
        CUDA_CHECK(cudaDeviceSynchronize()); // wait for pageable H2D DMA completion
        auto t1=Clock::now();
        CUDA_CHECK(cudaEventRecord(ev.start));
        launch();
        CUDA_CHECK(cudaEventRecord(ev.stop));
        CUDA_CHECK(cudaEventSynchronize(ev.stop)); // kernel fully complete before D2H
        auto t2=Clock::now();
        CUDA_CHECK(cudaMemcpy(gpu.rgb.data(),dOut.p,gpu.rgb.size(),cudaMemcpyDeviceToHost));
        CUDA_CHECK(cudaDeviceSynchronize());
        auto t3=Clock::now();
        float deviceMs=0.f;
        CUDA_CHECK(cudaEventElapsedTime(&deviceMs,ev.start,ev.stop));
        return {msBetween(t0,t1),msBetween(t1,t2),msBetween(t2,t3),
                msBetween(t0,t3),static_cast<double>(deviceMs)};
    };
    std::cout<<"GPU: "<<prop.name<<" (SM "<<prop.major<<'.'<<prop.minor<<")\n"
             <<"Input: "<<input.w<<'x'<<input.h<<" -> output: "<<g.outW<<'x'<<g.outH
             <<" expanded; angle="<<o.angle<<" deg CCW\n"
             <<"Grid ("<<grid.x<<','<<grid.y<<"), block ("<<block.x<<','<<block.y<<")\n"
             <<"H2D bytes="<<input.rgb.size()<<", D2H bytes="<<gpu.rgb.size()<<'\n'
             <<"Warmups="<<o.warmup<<", repetitions="<<o.repeats<<'\n'
             <<"Timing: synchronous pageable host-copy stages; allocation and disk I/O excluded.\n";
    for(int i=0;i<o.warmup;++i)(void)probe();
    std::vector<StageTiming> trials;
    trials.reserve(static_cast<size_t>(o.repeats));
    for(int i=0;i<o.repeats;++i)trials.push_back(probe());

    // Reference CPU is for correctness only, NOT a CPU speedup baseline.
    rotateCpu(input,cpu,g);
    uint64_t diffGtOne=0,diffAny=0;int maxDifference=0;
    for(size_t i=0;i<gpu.rgb.size();++i){
        int delta=std::abs(int(cpu.rgb[i])-int(gpu.rgb[i]));
        if(delta>1) ++diffGtOne;
        if(delta>0) ++diffAny;
        maxDifference=std::max(maxDifference,delta);
    }
    std::vector<double> h,k,d,t,e;
    double maxAdditiveError=0.;int stageViolations=0;
    for(const auto& x:trials){
        h.push_back(x.h2dMs);k.push_back(x.kernelStageMs);
        d.push_back(x.d2hMs);t.push_back(x.totalMs);e.push_back(x.deviceKernelMs);
        maxAdditiveError=std::max(maxAdditiveError,
          std::abs((x.h2dMs+x.kernelStageMs+x.d2hMs)-x.totalMs));
        if(x.deviceKernelMs>x.kernelStageMs+0.1) ++stageViolations;
    }
    Summary hs=stats(h),ks=stats(k),ds=stats(d),ts=stats(t),es=stats(e);
    printStats("H2D transfer stage",hs);
    printStats("Kernel stage (host wall)",ks);
    printStats("D2H transfer stage",ds);
    printStats("Total staged pipeline",ts);
    printStats("Kernel device event only",es);
    std::cout<<std::fixed<<std::setprecision(2)
             <<"Share of staged pipeline: H2D "<<100.*hs.mean/ts.mean
             <<"%, kernel stage "<<100.*ks.mean/ts.mean
             <<"%, D2H "<<100.*ds.mean/ts.mean<<"%\n"
             <<"Device kernel event / staged pipeline = "<<100.*es.mean/ts.mean<<"%\n"
             <<"Max stage-sum error = "<<std::setprecision(7)<<maxAdditiveError<<" ms\n"
             <<"Kernel-event > host kernel-stage violations = "<<stageViolations<<'\n'
             <<"Validation: max channel difference="<<maxDifference
             <<", channels differing by >1="<<diffGtOne
             <<", any difference="<<diffAny<<'\n';
    if(diffGtOne||stageViolations||maxAdditiveError>0.002)
        throw std::runtime_error("Validation or timing consistency FAILED");
    std::cout<<"PASS: correctness +/-1; coherent staged timing.\n";
    saveBmp(o.output,gpu);
    std::cout<<"Saved "<<o.output<<'\n';
    appendProbeCsv(o.csv,prop,o,input,g,trials,maxDifference,diffGtOne);
    appendProbeRaw(o.rawCsv,o,input,trials);
    if(!o.csv.empty())std::cout<<"Saved summary "<<o.csv<<'\n';
    if(!o.rawCsv.empty())std::cout<<"Saved raw "<<o.rawCsv<<'\n';
    return 0;
  } catch(const std::exception& e){
    std::cerr<<"ERROR: "<<e.what()<<'\n';return 1;
  }
}
