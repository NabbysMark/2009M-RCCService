// From an x86 Visual Studio command prompt in the repository root:
// cl /std:c++17 /EHsc tests\aspect.cpp /Foout\aspect.obj /Feout\aspect.exe gdiplus.lib crypt32.lib ole32.lib && out\aspect.exe
#include "../src/common.h"
#include <cassert>

static void verify(int w,int h,bool transparent){
    using namespace Gdiplus;
    Frame f{600,400,vector<DWORD>(600*400,0xffff00ff)};
    for(int y=150;y<250;++y)
        for(int x=250;x<350;++x)f.pixels[y*f.w+x]=0xffffffff;
    Job j{};
    j.w=w;j.h=h;j.sky=transparent;
    auto encoded=png(f,j);
    DWORD len=DWORD(encoded.size());
    vector<BYTE> bytes(len);
    check(CryptStringToBinaryA(encoded.c_str(),0,CRYPT_STRING_BASE64,bytes.data(),&len,nullptr,nullptr)!=0,"decode");
    ComPtr<IStream> stream;
    check(SUCCEEDED(CreateStreamOnHGlobal(nullptr,TRUE,&stream))&&
        SUCCEEDED(stream->Write(bytes.data(),len,nullptr))&&SUCCEEDED(stream->Seek({},STREAM_SEEK_SET,nullptr)),"stream");
    Bitmap result(stream.Get());
    assert(result.GetWidth()==UINT(w)&&result.GetHeight()==UINT(h));
    Color pixel;
    result.GetPixel(0,0,&pixel);
    assert(pixel.GetAlpha()==(transparent?0:255));
    int across=0,down=0;
    for(int x=0;x<w;++x){result.GetPixel(x,h/2,&pixel);across+=pixel.GetGreen()>127&&pixel.GetAlpha()>127;}
    for(int y=0;y<h;++y){result.GetPixel(w/2,y,&pixel);down+=pixel.GetGreen()>127&&pixel.GetAlpha()>127;}
    printf("%dx%d sky=%d square=%dx%d\n",w,h,transparent,across,down);
    assert(across>0&&down>0&&abs(across-down)<=1);
}
int main(){
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token;
    check(Gdiplus::GdiplusStartup(&token,&input,nullptr)==Gdiplus::Ok,"GDI+");
    auto thumb=captureSize(32,32),large=captureSize(2048,2048,1800,1024);
    assert(thumb.cx==400&&thumb.cy==400&&large.cx==1024&&large.cy==1024);
    for(bool sky:{false,true}){
        verify(32,32,sky);verify(2048,2048,sky);verify(1280,720,sky);
        verify(512,1024,sky);verify(600,400,sky);
    }
    Gdiplus::GdiplusShutdown(token);
}
