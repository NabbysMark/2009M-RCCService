#pragma once
#include "common.h"
#include <shellapi.h>
#include <shlwapi.h>
#include <xmllite.h>
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"shlwapi.lib")
#pragma comment(lib,"xmllite.lib")

namespace games {
// Only the client process configuration selects the backend. A request may
// repeat that value, but cannot select a different HTTP destination.
static wstring configuredBaseUrl(){
    int argc=0;
    auto args=CommandLineToArgvW(GetCommandLineW(),&argc);
    check(args!=nullptr,"cannot read client arguments");
    struct FreeArgs { LPWSTR* p; ~FreeArgs(){LocalFree(p);} } cleanup{args};
    for(int i=1;i<argc;++i){
        if(!_wcsicmp(args[i],L"-BaseUrl")){
            check(i+1<argc,"missing -BaseUrl value");
            return args[i+1];
        }
    }

    wchar_t exe[MAX_PATH]{};
    DWORD len=GetModuleFileNameW(nullptr,exe,MAX_PATH);
    check(len&&len<MAX_PATH,"cannot locate client settings");
    wstring path(exe);
    path.resize(path.rfind(L'\\')+1);
    path+=L"AppSettings.xml";
    ComPtr<IStream> input;
    check(SUCCEEDED(SHCreateStreamOnFileEx(path.c_str(),STGM_READ|STGM_SHARE_DENY_WRITE,0,FALSE,nullptr,&input)),
          "cannot open AppSettings.xml beside the client");
    STATSTG stat{};
    check(SUCCEEDED(input->Stat(&stat,STATFLAG_NONAME))&&stat.cbSize.QuadPart<=1024*1024,"invalid AppSettings.xml size");
    ComPtr<IXmlReader> reader;
    check(SUCCEEDED(CreateXmlReader(IID_PPV_ARGS(&reader),nullptr))&&
          SUCCEEDED(reader->SetProperty(XmlReaderProperty_DtdProcessing,DtdProcessing_Prohibit))&&
          SUCCEEDED(reader->SetInput(input.Get())),"cannot read AppSettings.xml");
    XmlNodeType node;
    HRESULT hr;
    wstring result;
    bool reading=false,found=false;
    while((hr=reader->Read(&node))==S_OK){
        if(node==XmlNodeType_Element){
            UINT depth=0;
            const wchar_t* name=nullptr;
            check(!reading&&SUCCEEDED(reader->GetDepth(&depth))&&SUCCEEDED(reader->GetLocalName(&name,nullptr)),
                  "invalid AppSettings.xml element");
            if(depth==0)check(!wcscmp(name,L"Settings"),"expected Settings root");
            if(depth==1&&!wcscmp(name,L"BaseUrl")){
                check(!found&&!reader->IsEmptyElement(),"expected one nonempty BaseUrl");
                found=reading=true;
            }
        }else if(reading&&node==XmlNodeType_EndElement)reading=false;
        else if(reading&&(node==XmlNodeType_Text||node==XmlNodeType_CDATA)){
            const wchar_t* value=nullptr;
            check(SUCCEEDED(reader->GetValue(&value,nullptr)),"cannot read BaseUrl");
            result+=value;
        }
    }
    check(SUCCEEDED(hr)&&found&&!reading,"expected Settings/BaseUrl in AppSettings.xml");
    return result;
}
static string normalizeOrigin(wstring value){
    auto start=value.find_first_not_of(L" \t\r\n");
    check(start!=wstring::npos,"empty client BaseUrl");
    value=value.substr(start,value.find_last_not_of(L" \t\r\n")-start+1);
    if(value.back()==L'/')value.pop_back();
    auto pos=value.find(L"://");
    check(pos!=wstring::npos&&value.size()<256&&value.find_first_not_of(
        L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-:",pos+3)==wstring::npos,
        "expected HTTP(S) BaseUrl with host and optional port");
    for(auto& c:value)if(c>=L'A'&&c<=L'Z')c+=L'a'-L'A';
    check(value.rfind(L"http://",0)==0||value.rfind(L"https://",0)==0,"invalid BaseUrl scheme");
    auto port=value.find(L':',pos+3);
    check(value.size()>pos+3&&port!=pos+3,"missing BaseUrl host");
    if(port!=wstring::npos){
        auto digits=value.substr(port+1);
        check(!digits.empty()&&digits.size()<=5&&digits.find_first_not_of(L"0123456789")==wstring::npos&&
              stoi(digits)>0&&stoi(digits)<=65535,"invalid BaseUrl port");
    }
    string result;
    for(wchar_t c:value)result.push_back(static_cast<char>(c));
    return result;
}
static const string& origin(const string& requested=""){
    static const string allowed=normalizeOrigin(configuredBaseUrl());
    check(requested.empty()||normalizeOrigin(wstring(requested.begin(),requested.end()))==allowed,
          "baseUrl must match the client's BaseUrl");
    return allowed;
}
}
