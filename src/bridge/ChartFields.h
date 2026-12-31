#pragma once
// Optional X-Plane chart fields. Decode single-component GRIB2 JPEG 2000 fields.
// Missing/unsupported layers never prevent the normal wind sampler from working.
#ifdef _WIN32
#include <cstdint>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <fstream>
#include <memory>
#include <vector>
#include "nav/grib2/grib2.h"
#include "nav/openjpeg/J2kDecoder.h"

namespace flightmap::charts {
inline bool unpackJpeg2000(const std::uint8_t* data, std::size_t size,
                           int nx, int ny, const g2int* drs, std::vector<float>& out) {
    std::vector<std::int32_t> samples;
    if (!j2k::decode(data, size, nx, ny, samples)) return false;
    // GRIB2 representation template 5.40, Y = (R + X * 2^E) * 10^-D.
    uint32_t bits=uint32_t(drs[0]);
    float ref;
    std::memcpy(&ref,&bits,sizeof(ref));
    double bin=std::ldexp(1.0,int(drs[1])), dec=std::pow(10.,-drs[2]);
    if (!std::isfinite(ref+bin+dec)) return false;
    out.resize(samples.size());
    for (size_t i=0;i<out.size();++i) out[i]=float((ref+samples[i]*bin)*dec);
    return true;
}

struct Field {
    std::vector<float> data;
    int nx=0, ny=0;
    double lon0=0, lat0=0, dx=0, dy=0, pressure=0;

    // Hazards use nearest neighbour: never interpolate CB height through a no-cloud sentinel.
    double at(double lat, double lon, bool smooth=false) const {
        if (data.empty()) return NAN;
        double x=std::fmod((lon-lon0)/dx,nx), y=(lat-lat0)/dy;
        if (x<0) x+=nx;
        if (y<0 || y>ny-1) return NAN;
        auto value=[&](int i,int j){return data[size_t(std::min(j,ny-1))*nx+i%nx];};
        if (!smooth) return value(int(x+.5),int(y+.5));
        int i=int(x),j=int(y);
        double a=x-i,b=y-j;
        return (1-b)*((1-a)*value(i,j)+a*value(i+1,j))+b*((1-a)*value(i,j+1)+a*value(i+1,j+1));
    }
};

// The X-Plane files contain one field per GRIB message. Inspect section 4 first
// so only the nearest pressure level in the multi-level turbulence file is decoded.
inline Field loadField(const std::string& file,int cat,int param,int surface,double targetHpa) {
    std::ifstream in(file,std::ios::binary|std::ios::ate);
    auto length=in.tellg();
    if (length<20 || length>64*1024*1024) return {};
    std::vector<unsigned char> bytes(static_cast<size_t>(length));
    if (!in.seekg(0).read(reinterpret_cast<char*>(bytes.data()),length)) return {};
    auto u32=[](const unsigned char* p){return (uint32_t(p[0])<<24)|(p[1]<<16)|(p[2]<<8)|p[3];};
    unsigned char* best=nullptr;
    const unsigned char* packed = nullptr;
    std::size_t packedSize = 0;
    bool jpeg=false;
    double pressure=0, delta=1e9;
    for (size_t pos=0;pos+20<=bytes.size();) {
        auto* p=bytes.data()+pos;
        size_t size=u32(p+12);
        if (std::memcmp(p,"GRIB",4) || p[7]!=2 || u32(p+8) || size<20 || size>bytes.size()-pos ||
            std::memcmp(p+size-4,"7777",4)) break;
        pos+=size;
        const unsigned char* sec[8]{};
        constexpr size_t minimum[]={0,21,5,72,34,21,6,5};
        size_t i=16;
        while (i+5<=size-4) {
            size_t n=u32(p+i), id=p[i+4];
            if (!id || id>7 || sec[id] || n<minimum[id] || n>size-4-i) break;
            sec[id]=p+i;
            i+=n;
        }
        auto* q=sec[4];
        if (i!=size-4 || !sec[1] || !sec[3] || !q || !sec[5] || !sec[6] || !sec[7] ||
            sec[3][12] || sec[3][13] || q[7] || q[8] || q[9]!=cat || q[10]!=param ||
            q[22]!=surface || sec[6][5]!=255 || u32(sec[3]+6)>2000000) continue;
        const auto* grid=sec[3];
        const auto count=u32(grid+6);
        const auto format=(sec[5][9]<<8)|sec[5][10];
        if (!count || uint64_t(u32(grid+30))*u32(grid+34)!=count || count!=u32(sec[5]+5) ||
            !((format==40 && u32(sec[5])>=23) || (format==3 && u32(sec[5])>=49))) continue;
        double hpa=surface==100 ? u32(q+24)*std::pow(10.,-int(q[23]))/100 : 0;
        if (std::abs(targetHpa-hpa)>=delta) continue;
        delta=std::abs(targetHpa-hpa);
        best=p;
        jpeg=format==40;
        pressure=hpa;
        packed=sec[7]+5;
        packedSize=u32(sec[7])-5;
    }
    if (!best || (surface==100 && (pressure<=0 || delta>targetHpa*.06))) return {};
    gribfield* raw=nullptr;
    if (g2_getfld(best,1,!jpeg,!jpeg,&raw)!=0 || !raw) return {};
    std::unique_ptr<gribfield,decltype(&g2_free)> g(raw,g2_free);
    if (!g->igdtmpl || g->igdtlen<19 || g->ngrdpts!=g->ndpts) return {};
    auto* grid=g->igdtmpl;
    Field f;
    f.nx=int(grid[7]); f.ny=int(grid[8]);
    if (f.nx<=1 || f.ny<=1 || int64_t(f.nx)*f.ny!=g->ngrdpts || (grid[18]&0x3f)) return {};
    f.lat0=grid[11]*1e-6; f.lon0=grid[12]*1e-6;
    f.dx=(grid[18]&128?-1:1)*grid[16]*1e-6;
    f.dy=(grid[18]&64?1:-1)*grid[17]*1e-6;
    if (!f.dy || std::abs(std::abs(f.dx)*f.nx-360)>.01) return {};
    f.pressure=pressure;
    if (jpeg) {
        if (g->idrtnum!=40 || !g->idrtmpl || !unpackJpeg2000(packed,packedSize,f.nx,f.ny,g->idrtmpl,f.data)) return {};
    } else if (g->fld) f.data.assign(g->fld,g->fld+g->ndpts);
    return f;
}
} // namespace flightmap::charts
#endif
