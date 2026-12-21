#pragma once
#include "common.h"
#include <charconv>
#include <variant>

namespace games {
static string origin(string url,const char* variable="RCC_GAME_ORIGIN",string fallback="https://testsite2.roblox.com"){
    char buf[256]{};
    check(GetEnvironmentVariableA(variable,buf,sizeof(buf))<sizeof(buf),"configured origin too long");
    string allowed=*buf?buf:fallback;
    if(url.empty())url=allowed;
    if(url.back()=='/')url.pop_back();
    check(url==allowed&&url.size()<256&&(url.rfind("https://",0)==0||url.rfind("http://",0)==0)&&
        url.size()>url.find("//")+2&&url.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-:",url.find("//")+2)==string::npos,
        "baseUrl must match RCC_GAME_ORIGIN (scheme and host, optional port, no path)");
    return url;
}
static void validatePlace(const string& url,const string& allowed){
    if(url.empty())return;
    check(url.size()<=2048&&url.find_first_not_of(
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-_~/?&=+%:")==string::npos,
        "invalid placeUrl characters");
    if(url.rfind("rbxasset://",0)==0){
        string file=url.substr(11);
        check(file.size()>5&&file.size()<=120&&file.substr(file.size()-5)==".rbxl"&&
            file.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.",0)==string::npos
            &&file.find("..")==string::npos,"expected rbxasset://filename.rbxl");
        return;
    }
    check(url.rfind(allowed+"/",0)==0&&url.size()>allowed.size()+1,
        "placeUrl must use the configured place origin or rbxasset://filename.rbxl");
}
}

// Job envelopes are flat. Reject duplicate keys, nested input, and lossy casts.
namespace jobs {
using Field=variant<string,int,bool>;
using Object=map<string,Field>;
class Envelope {
    string_view text;
    size_t i=0;
    void space(){
        for(;;){
            while(i<text.size()&&strchr(" \r\t\n",text[i]))++i;
            if(text.substr(i,2)!="//")return;
            while(i<text.size()&&text[i]!='\n')++i;
        }
    }
    bool take(char c){
        space();if(i==text.size()||text[i]!=c)return false;
        ++i;return true;
    }
    char next(){check(i<text.size(),"unexpected end of JSON");return text[i++];}
    string quoted(){
        check(take('"'),"expected JSON string");
        string result;
        for(;;){
            unsigned char c=next();
            if(c=='"')return result;
            check(c>=32&&c<=126,"job fields must be printable ASCII");
            if(c=='\\'){
                c=next();
                if(c=='u'){
                    unsigned n=0;
                    for(int k=0;k<4;++k){
                        unsigned char d=next();
                        check(isxdigit(d)!=0,"invalid Unicode escape");
                        n=16*n+(isdigit(d)?d-'0':tolower(d)-'a'+10);
                    }
                    check(n>=32&&n<=126,"unsupported job character");
                    c=(unsigned char)n;
                }else check(c=='"'||c=='/'||c=='\\',"invalid job string escape");
            }
            result+=char(c);
            check(result.size()<=2048,"job string too long");
        }
    }
    Field value(){
        space();
        if(text.substr(i,1)=="\"")return quoted();
        if(text.substr(i,4)=="true"){i+=4;return true;}
        if(text.substr(i,5)=="false"){i+=5;return false;}
        size_t start=i;
        while(i<text.size()&&text[i]>='0'&&text[i]<='9')++i;
        int n=0;
        check(start!=i&&(i-start==1||text[start]!='0')&&
              from_chars(text.data()+start,text.data()+i,n).ec==errc{},
              "expected a string, boolean or nonnegative integer");
        return n;
    }
public:
    explicit Envelope(string_view body):text(body){}
    Object read(){
        check(text.find('\0')==text.npos&&take('{'),"expected JSON object");
        Object fields;
        while(!take('}')){
            auto key=quoted();
            check(take(':'),"expected colon after field");
            check(fields.size()<16&&fields.emplace(key,value()).second,"duplicate or excessive job fields");
            if(take('}'))break;
            check(take(','),"expected comma between fields");
        }
        space();check(i==text.size(),"unexpected data after job");return fields;
    }
};
template<class T> T field(Object& o,const char* key,T fallback){
    auto it=o.find(key);
    if(it==o.end())return fallback;
    if(!holds_alternative<T>(it->second))throw runtime_error(string("wrong field type for ")+key);
    auto result=get<T>(it->second);o.erase(it);return result;
}
inline void validateAppearance(const string& url){
    if(url.empty())return;
    char configured[512]{};
    DWORD size=GetEnvironmentVariableA("RCC_APPEARANCE_ORIGIN",configured,sizeof(configured));
    check(size<sizeof(configured),"appearance origin too long");
    string origin=*configured?configured:"https://testsite2.roblox.com";
    check(origin.rfind("https://",0)==0&&origin.size()>8&&origin.find_first_not_of(
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-:",8)==string::npos,
        "configure RCC_APPEARANCE_ORIGIN as an HTTPS origin without a trailing slash");
    check(url.rfind(origin+"/",0)==0&&url.size()<=2048&&url.find_first_not_of(
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-_~/?&=+%:",origin.size())==string::npos,
        "characterAppearanceUrl must use the configured HTTPS appearance origin");
}
inline Job renderJob(Object fields){
    const string kind=field<string>(fields,"renderType","");
    check(kind=="avatar"||kind=="place"||kind=="model","renderType must be avatar, model or place");
    Job j{};
    j.player=kind=="avatar";
    j.model=kind=="model";
    j.w=field<int>(fields,"width",kind=="place"?1280:400);
    j.h=field<int>(fields,"height",kind=="place"?720:400);
    check(j.w>=1&&j.h>=1&&j.w<=2048&&j.h<=2048,"dimensions must be 1..2048");
    j.sky=field<bool>(fields,"hideSky",kind!="place");
    if(j.player){
        j.appearance=field<string>(fields,"characterAppearanceUrl","");
        validateAppearance(j.appearance);
    }else if(j.model){
        j.assetUrl=field<string>(fields,"modelUrl","");
        auto& url=j.assetUrl;
        check(!url.empty(),"modelUrl is required");
        if(url.rfind("rbxasset://",0)==0){
            string file=url.substr(11);
            check(file.size()>5&&file.size()<=120&&file.substr(file.size()-5)==".rbxm"&&
                file.front()!='/'&&file.find("..")==string::npos&&file.find("//")==string::npos&&
                file.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_./- ")==string::npos,
                "expected rbxasset://filename.rbxm");
        }else{
            auto allowed=games::origin("","RCC_MODEL_ORIGIN",games::origin("","RCC_PLACE_ORIGIN",games::origin("")));
            check(url.rfind(allowed+"/",0)==0&&url.size()>allowed.size()+1&&url.find_first_not_of(
                "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-_~/?&=+%:")==string::npos,
                "modelUrl must use the configured model origin");
        }
    }else if(fields.count("placeUrl")){
        check(!fields.count("place"),"specify only one of placeUrl or place");
        j.assetUrl=field<string>(fields,"placeUrl","");
        check(!j.assetUrl.empty(),"placeUrl cannot be empty");
        games::validatePlace(j.assetUrl,games::origin("","RCC_PLACE_ORIGIN",games::origin("")));
    }else{
        check(fields.count("place")!=0,"expected placeUrl or place");
        string name=field<string>(fields,"place","");
        check(name.size()>5&&name.size()<=101&&name.substr(name.size()-5)==".rbxl","place must be a local .rbxl filename");
        name.resize(name.size()-5);
        check(name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_ -")==string::npos&&
            name.front()!=' '&&name.front()!='-',"invalid place name");
        strcpy_s(j.place,name.c_str());
    }
    j.delay=field<int>(fields,"delayMs",j.appearance.empty()?0:750);
    check(j.delay<=5000,"delayMs must be 0..5000");
    if(!fields.empty())throw runtime_error("unknown render field: "+fields.begin()->first);
    return j;
}
}
