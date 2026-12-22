#pragma once
#define NOMINMAX
#include <winsock2.h>
#include <windows.h>
#include <wincrypt.h>
#include <gdiplus.h>
#include <wrl/client.h>
#include <string>
#include <vector>
#include <stdexcept>
#include <algorithm>
#include <cstdio>
#include <cstdarg>
#include "console_log.h"
inline FILE* renderLog=nullptr;
inline void report(const char* fmt,...){
    va_list args;
    va_start(args,fmt);
    consoleLog::print(fmt,args);
    va_end(args);
    if(renderLog){
        va_start(args,fmt);
        vfprintf(renderLog,fmt,args);
        va_end(args);
        fflush(renderLog);
    }
}
inline void reportLine(const char* line){report("%s\n",line);}
using namespace std;
using Microsoft::WRL::ComPtr;
inline void check(bool ok,const char* why){if(!ok) throw runtime_error(why);}
#include "script.h"
struct Frame { int w=0,h=0; vector<DWORD> pixels; };
// Give small thumbnails enough room for Studio's minimum window size.
inline SIZE captureSize(int w,int h,int maxW=2048,int maxH=2048){
    double scale=min({max(1.0,400.0/min(w,h)),double(maxW)/w,double(maxH)/h});
    return {max(1L,lround(w*scale)),max(1L,lround(h*scale))};
}
inline string png(Frame& f,Job j){
    using namespace Gdiplus;
    // Key the supplied saturated magenta, including gaps enclosed by geometry.
    auto& p=f.pixels;
    for(auto& c:p)c|=0xff000000;
    if(j.sky){
        size_t keyed=0;
        for(auto& c:p){
            int r=(c>>16)&255,g=(c>>8)&255,b=c&255;
            if(min(r,b)>=224&&g<=30&&abs(r-b)<=24){c=0;++keyed;}
        }
        if(!keyed)reportLine("[RCC] No key pixels found. Check sky loading or scene coverage.");
    }
    Bitmap src(f.w,f.h,f.w*4,PixelFormat32bppARGB,(BYTE*)p.data());
    Bitmap dst(j.w,j.h,PixelFormat32bppARGB);
    {
        Graphics g(&dst);
        g.SetCompositingMode(CompositingModeSourceCopy);
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        ImageAttributes attrs;attrs.SetWrapMode(WrapModeTileFlipXY);
        // The D3D back buffer can differ from the requested viewport. Keep
        // keyed subjects intact and fill opaque scenes with a centered crop.
        const double sx=double(j.w)/f.w,sy=double(j.h)/f.h;
        const double scale=j.sky?min(sx,sy):max(sx,sy);
        const REAL w=REAL(f.w*scale),h=REAL(f.h*scale);
        RectF target((j.w-w)*0.5f,(j.h-h)*0.5f,w,h);
        check(g.Clear(Color(0,0,0,0))==Ok,"clear failed");
        check(g.DrawImage(&src,target,0.f,0.f,REAL(f.w),REAL(f.h),UnitPixel,&attrs)==Ok,"resize failed");
    }
    ComPtr<IStream> stream;
    CLSID encoder={0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0,0,0xf8,0x1e,0xf3,0x2e}};
    check(SUCCEEDED(CreateStreamOnHGlobal(nullptr,TRUE,&stream))&&dst.Save(stream.Get(),&encoder)==Ok,"PNG failed");
    STATSTG stat{};check(SUCCEEDED(stream->Stat(&stat,STATFLAG_NONAME)),"PNG size failed");
    vector<BYTE> bytes(stat.cbSize.LowPart);
    ULONG read=0;stream->Seek({},STREAM_SEEK_SET,nullptr);
    check(stream->Read(bytes.data(),stat.cbSize.LowPart,&read)==S_OK,"PNG read failed");
    DWORD len=0, flags=CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF;
    check(CryptBinaryToStringA(bytes.data(),read,flags,nullptr,&len)!=0,"base64 size");
    string out(len,0);
    check(CryptBinaryToStringA(bytes.data(),read,flags,out.data(),&len)!=0,"base64 failed");
    out.resize(len);return out;
}
