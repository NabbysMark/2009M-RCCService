#pragma once
#include "common.h"
#include <winhttp.h>
#include <xmllite.h>
#include <shlwapi.h>
#pragma comment(lib,"winhttp.lib")
#pragma comment(lib,"xmllite.lib")
#pragma comment(lib,"shlwapi.lib")

// Convert legacy XML assets into disposable, script-free local scenes.
// No URL or XML text is interpolated into the Studio command.
namespace places {
constexpr DWORD limit=64*1024*1024;
struct Internet {
    HINTERNET h;
    explicit Internet(HINTERNET handle):h(handle){check(h!=nullptr,"asset connection failed");}
    ~Internet(){WinHttpCloseHandle(h);}
    Internet(const Internet&)=delete;
};
static ComPtr<IStream> openSource(const string& url,const wstring& content){
    ComPtr<IStream> stream;
    wstring full(url.begin(),url.end());
    if(url.rfind("rbxasset://",0)==0){
        auto path=content+full.substr(11);
        check(SUCCEEDED(SHCreateStreamOnFileEx(path.c_str(),STGM_READ|STGM_SHARE_DENY_WRITE,0,FALSE,nullptr,&stream)),
              "local asset unavailable under content");
        STATSTG stat{};
        check(SUCCEEDED(stream->Stat(&stat,STATFLAG_NONAME))&&stat.cbSize.QuadPart<=limit,"asset exceeds 64 MiB");
        return stream;
    }
    URL_COMPONENTS parts{sizeof(parts)};
    parts.dwHostNameLength=parts.dwUrlPathLength=parts.dwExtraInfoLength=DWORD(-1);
    check(WinHttpCrackUrl(full.c_str(),0,0,&parts)!=FALSE,"invalid asset URL");
    wstring host(parts.lpszHostName,parts.dwHostNameLength);
    wstring target(parts.lpszUrlPath,parts.dwUrlPathLength);
    if(parts.dwExtraInfoLength)target.append(parts.lpszExtraInfo,parts.dwExtraInfoLength);
    Internet session(WinHttpOpen(L"RCCService",WINHTTP_ACCESS_TYPE_NO_PROXY,nullptr,nullptr,0));
    check(WinHttpSetTimeouts(session.h,4000,4000,5000,8000)!=FALSE,"asset timeouts unavailable");
    Internet conn(WinHttpConnect(session.h,host.c_str(),parts.nPort,0));
    Internet req(WinHttpOpenRequest(conn.h,L"GET",target.c_str(),nullptr,nullptr,nullptr,
        parts.nScheme==INTERNET_SCHEME_HTTPS?WINHTTP_FLAG_SECURE:0));
    DWORD disabled=WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION;
    check(WinHttpSetOption(req.h,WINHTTP_OPTION_DISABLE_FEATURE,&disabled,sizeof(disabled))!=FALSE,"asset policy failed");
    auto start=GetTickCount64();
    check(WinHttpSendRequest(req.h,nullptr,0,nullptr,0,0,0)&&WinHttpReceiveResponse(req.h,nullptr),"asset request failed");
    DWORD status=0,size=sizeof(status);
    check(WinHttpQueryHeaders(req.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&status,&size,nullptr)
          &&status==200,"asset server must return HTTP 200 without redirects");
    stream.Attach(SHCreateMemStream(nullptr,0));
    check(stream.Get()!=nullptr,"asset buffer failed");
    BYTE buf[32768];DWORD total=0,n;
    for(;;){
        check(GetTickCount64()-start<20000&&WinHttpReadData(req.h,buf,sizeof(buf),&n),"asset download failed or timed out");
        if(!n)break;
        total+=n;
        check(total<=limit,"asset exceeds 64 MiB");
        ULONG written=0;
        check(SUCCEEDED(stream->Write(buf,n,&written))&&written==n,"asset buffering failed");
    }
    check(SUCCEEDED(stream->Seek({},STREAM_SEEK_SET,nullptr)),"asset seek failed");
    return stream;
}
static void xml(HRESULT hr,int line){
    if(FAILED(hr)){
        report("[RCC] XML error 0x%08lx at line %d\n",hr,line);
        throw runtime_error("invalid or unsupported XML asset");
    }
}
static wstring attribute(IXmlReader* r,const wchar_t* name){
    if(r->MoveToAttributeByName(name,nullptr)!=S_OK)return {};
    const wchar_t* v=nullptr;
    xml(r->GetValue(&v,nullptr),__LINE__);
    wstring value(v);
    xml(r->MoveToElement(),__LINE__);
    return value;
}
static void convert(IStream* input,IStream* output,bool model){
    ComPtr<IXmlReader> reader;
    ComPtr<IXmlWriter> writer;
    xml(CreateXmlReader(IID_PPV_ARGS(&reader),nullptr),__LINE__);
    xml(CreateXmlWriter(IID_PPV_ARGS(&writer),nullptr),__LINE__);
    auto r=reader.Get();auto w=writer.Get();
    xml(r->SetProperty(XmlReaderProperty_DtdProcessing,DtdProcessing_Prohibit),__LINE__);
    xml(r->SetProperty(XmlReaderProperty_MaxElementDepth,128),__LINE__);
    xml(r->SetInput(input),__LINE__);
    xml(w->SetOutput(output),__LINE__);
    xml(w->WriteStartElement(nullptr,L"roblox",nullptr),__LINE__);
    xml(w->WriteAttributeString(nullptr,L"version",nullptr,L"4"),__LINE__);
    xml(w->WriteElementString(nullptr,L"External",nullptr,L"null"),__LINE__);
    xml(w->WriteElementString(nullptr,L"External",nullptr,L"nil"),__LINE__);
    XmlNodeType node;
    HRESULT hr;
    UINT depth=0,skip=UINT_MAX;
    bool found=false,inside=false;
    while((hr=r->Read(&node))==S_OK){
        // Count open elements explicitly so start and end tags share the same level.
        if(node==XmlNodeType_EndElement){check(depth!=0,"unbalanced XML");--depth;}
        const UINT level=depth;
        if(node==XmlNodeType_Element&&!r->IsEmptyElement())++depth;
        if(skip!=UINT_MAX){
            if(node==XmlNodeType_EndElement&&level==skip)skip=UINT_MAX;
            continue;
        }
        if(node==XmlNodeType_Element){
            const wchar_t* raw=nullptr;
            xml(r->GetLocalName(&raw,nullptr),__LINE__);
            wstring tag(raw);
            if(!level){check(tag==L"roblox","expected Roblox XML");continue;}
            bool empty=r->IsEmptyElement()!=FALSE;
            auto cls=attribute(r,L"class");
            auto name=attribute(r,L"name");
            bool drop=false;
            if(level==1){
                drop=found||tag!=L"Item"||(!model&&cls!=L"Workspace");
                if(!drop){
                    check(!empty&&!cls.empty(),"empty asset root");
                    check(!model||cls!=L"Workspace","expected a model, received a place");
                    found=inside=true;
                    if(!model)cls=L"Model";
                }
            }
            if(tag==L"Item"){
                wstring lower=cls;
                for(auto& c:lower)c=(wchar_t)towlower(c);
                if(lower.find(L"script")!=wstring::npos||lower==L"sound"||lower==L"hopperbin"){
                    check(level!=1,"unsupported model class");
                    drop=true;
                }
            }
            if(tag==L"Ref"&&name==L"CurrentCamera")drop=true;
            if(drop){if(!empty)skip=level;continue;}
            if(tag==L"url"){
                wstring value;
                if(!empty){
                    while((hr=r->Read(&node))==S_OK&&node!=XmlNodeType_EndElement){
                        check(node==XmlNodeType_Text||node==XmlNodeType_CDATA,"invalid content URL");
                        const wchar_t* v=nullptr;xml(r->GetValue(&v,nullptr),__LINE__);value+=v;
                    }
                    check(hr==S_OK,"incomplete content URL");
                    --depth;
                }
                bool local=value.rfind(L"rbxasset://",0)==0&&value.find(L"..")==wstring::npos&&
                    value.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_ ./\\-",11)==wstring::npos;
                xml(w->WriteStartElement(nullptr,local?L"url":L"null",nullptr),__LINE__);
                if(local)xml(w->WriteString(value.c_str()),__LINE__);
                xml(w->WriteFullEndElement(),__LINE__);
                continue;
            }
            xml(w->WriteStartElement(nullptr,tag.c_str(),nullptr),__LINE__);
            if(!cls.empty())xml(w->WriteAttributeString(nullptr,L"class",nullptr,cls.c_str()),__LINE__);
            if(!name.empty())xml(w->WriteAttributeString(nullptr,L"name",nullptr,name.c_str()),__LINE__);
            auto ref=attribute(r,L"referent");
            if(!ref.empty())xml(w->WriteAttributeString(nullptr,L"referent",nullptr,ref.c_str()),__LINE__);
            if(empty)xml(w->WriteFullEndElement(),__LINE__);
        }else if(inside&&node==XmlNodeType_EndElement){
            xml(w->WriteFullEndElement(),__LINE__);
            if(level==1)inside=false;
        }else if(inside&&(node==XmlNodeType_Text||node==XmlNodeType_CDATA)){
            const wchar_t* value=nullptr;xml(r->GetValue(&value,nullptr),__LINE__);
            xml(w->WriteString(value),__LINE__);
        }
    }
    xml(hr,__LINE__);
    check(found&&!inside,model?"model contains no object":"place contains no Workspace");
    xml(w->WriteFullEndElement(),__LINE__);
    xml(w->Flush(),__LINE__);
}
struct TemporaryModel {
    wstring path;
    ~TemporaryModel(){if(!path.empty()&&!DeleteFileW(path.c_str()))reportLine("[RCC] Temporary scene cleanup failed");}
    void prepare(Job& j){
        wchar_t exe[MAX_PATH]{};
        DWORD len=GetModuleFileNameW(nullptr,exe,MAX_PATH);
        check(len&&len<MAX_PATH,"client path unavailable");
        wstring content(exe);
        content.resize(content.rfind(L'\\')+1);
        content+=L"content\\";
        auto input=openSource(j.assetUrl,content);
        auto folder=content+L"RCCPlaces";
        check(CreateDirectoryW(folder.c_str(),nullptr)||GetLastError()==ERROR_ALREADY_EXISTS,"cannot create RCCPlaces");
        GUID id{};
        check(SUCCEEDED(CoCreateGuid(&id)),"scene identifier failed");
        strcpy_s(j.place,"RCC_");
        for(int i=0;i<16;++i)sprintf_s(j.place+4+i*2,sizeof(j.place)-4-i*2,"%02x",((BYTE*)&id)[i]);
        wstring target=folder+L"\\"+wstring(j.place,j.place+strlen(j.place))+L".rbxm";
        ComPtr<IStream> output;
        check(SUCCEEDED(SHCreateStreamOnFileEx(target.c_str(),STGM_WRITE|STGM_SHARE_EXCLUSIVE|STGM_FAILIFTHERE,
              FILE_ATTRIBUTE_NORMAL,TRUE,nullptr,&output)),"cannot write temporary scene");
        path=move(target);
        convert(input.Get(),output.Get(),j.model);
        xml(output->Commit(STGC_DEFAULT),__LINE__);
    }
};
}