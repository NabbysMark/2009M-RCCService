#pragma once
#include "common.h"
#include <bcrypt.h>
#include <shlobj.h>
#pragma comment(lib,"bcrypt.lib")
#pragma comment(lib,"shell32.lib")

namespace auth {
struct File {
    HANDLE value;
    explicit File(HANDLE h):value(h){}
    File(const File&)=delete;
    ~File(){if(value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
};
struct Buffer {
    DATA_BLOB blob{};
    ~Buffer(){
        if(blob.pbData){
            SecureZeroMemory(blob.pbData,blob.cbData);
            LocalFree(blob.pbData);
        }
    }
};
inline wstring folder(){
    wchar_t path[MAX_PATH]{};
    check(SUCCEEDED(SHGetFolderPathW(nullptr,CSIDL_LOCAL_APPDATA,nullptr,SHGFP_TYPE_CURRENT,path)),
          "cannot locate LocalAppData");
    wstring dir=wstring(path)+L"\\2009M-RCCService";
    check(CreateDirectoryW(dir.c_str(),nullptr)||GetLastError()==ERROR_ALREADY_EXISTS,
          "cannot create the per-user RCC directory");
    return dir;
}
inline string saved(const wstring& path){
    BYTE bytes[32]{};
    File file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                          FILE_ATTRIBUTE_NORMAL,nullptr));
    if(file.value!=INVALID_HANDLE_VALUE){
        LARGE_INTEGER size{};
        check(GetFileSizeEx(file.value,&size)&&size.QuadPart>0&&size.QuadPart<=8192,
              "invalid saved RCC token file");
        vector<BYTE> data(static_cast<size_t>(size.QuadPart));
        DWORD n=0;
        check(ReadFile(file.value,data.data(),(DWORD)data.size(),&n,nullptr)&&n==data.size(),
              "cannot read the saved RCC token");
        DATA_BLOB encrypted{n,data.data()};
        Buffer plain;
        check(CryptUnprotectData(&encrypted,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,
              &plain.blob)&&plain.blob.cbData==sizeof(bytes),"cannot unlock the saved RCC token for this user");
        memcpy(bytes,plain.blob.pbData,sizeof(bytes));
    }else{
        check(GetLastError()==ERROR_FILE_NOT_FOUND,"cannot open the saved RCC token");
        check(BCryptGenRandom(nullptr,bytes,sizeof(bytes),BCRYPT_USE_SYSTEM_PREFERRED_RNG)==0,
              "RCC token generation failed");
        DATA_BLOB plain{sizeof(bytes),bytes};
        Buffer encrypted;
        check(CryptProtectData(&plain,L"RCCService",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,
              &encrypted.blob)!=FALSE,"cannot protect the RCC token");
        File out(CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        check(out.value!=INVALID_HANDLE_VALUE,"cannot create the saved RCC token");
        DWORD n=0;
        check(WriteFile(out.value,encrypted.blob.pbData,encrypted.blob.cbData,&n,nullptr)&&
              n==encrypted.blob.cbData&&FlushFileBuffers(out.value),"cannot save the RCC token");
    }
    char result[48]{};
    DWORD length=sizeof(result);
    BOOL ok=CryptBinaryToStringA(bytes,sizeof(bytes),CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,result,&length);
    SecureZeroMemory(bytes,sizeof(bytes));
    check(ok&&length==44,"cannot encode the RCC token");
    return string(result,length);
}
inline string token(bool test){
    char value[129]{};
    DWORD n=GetEnvironmentVariableA("RCC_TOKEN",value,sizeof(value));
    if(n){
        SetEnvironmentVariableA("RCC_TOKEN",nullptr);
        check(n>=32&&n<=128,"RCC_TOKEN must be 32-128 printable ASCII characters");
        for(DWORD i=0;i<n;++i)check(value[i]>=32&&value[i]<=126,"invalid RCC_TOKEN character");
        return string(value,n);
    }
    return saved(folder()+(test?L"\\test-token.dpapi":L"\\token.dpapi"));
}
}
