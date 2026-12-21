#pragma once
#include "game_worker.h"
#include <deque>
namespace games {
struct Server {
    string id,origin,placeUrl,placeOrigin,status="starting";
    int port,place;
    ULONGLONG deadline,finished=0;
    DWORD pid=0;
    deque<string> lines;
    void log(string line){
        if(lines.size()==capacity)lines.pop_front();
        report("[RCC][%s] %s\n",id.c_str(),line.c_str());
        lines.push_back(move(line));
    }
    void stop(string reason){
        status=move(reason);
        log(status);
    }
    bool active()const{return status=="running"||status=="starting";}
    void expire(ULONGLONG now){if(active()&&now>=deadline)stop("expired");}
    string json()const{
        auto now=GetTickCount64();
        string result="{\"jobId\":\""+id+"\",\"status\":\""+status+"\",\"port\":"+to_string(port)+
            ",\"pid\":"+to_string(pid)+",\"remainingSeconds\":"+
            to_string(active()&&deadline>now?(deadline-now+999)/1000:0)+",\"output\":[";
        for(auto& line:lines){
            if(result.back()!='[')result+=',';
            result+='"';
            for(char c:line){if(c=='"'||c=='\\')result+='\\';result+=c;}
            result+='"';
        }
        return result+"]}";
    }
};
static mutex registry;
static map<string,shared_ptr<Server>> servers;
struct Process {
    HANDLE group=nullptr,mem=nullptr;
    PROCESS_INFORMATION pi{};
    Channel* view=nullptr;
    unsigned cursor=0;
    ~Process(){
        if(group)CloseHandle(group);
        if(pi.hThread)CloseHandle(pi.hThread);
        if(pi.hProcess)CloseHandle(pi.hProcess);
        if(view)UnmapViewOfFile(view);
        if(mem)CloseHandle(mem);
    }
    void start(const Server& s){
        GUID guid{};
        check(SUCCEEDED(CoCreateGuid(&guid)),"job identifier failed");
        char key[80]="Local\\RCC-game-";
        const auto prefix=strlen(key);
        for(int i=0;i<16;++i)sprintf_s(key+prefix+i*2,sizeof(key)-prefix-i*2,"%02x",((BYTE*)&guid)[i]);
        mem=CreateFileMappingA(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Channel),key);
        check(mem&&GetLastError()!=ERROR_ALREADY_EXISTS,"job channel failed");
        view=(Channel*)MapViewOfFile(mem,FILE_MAP_ALL_ACCESS,0,0,sizeof(Channel));
        check(view!=nullptr,"job mapping failed");
        view->port=s.port;view->place=s.place;
        strcpy_s(view->placeOrigin,s.placeOrigin.c_str());
        strcpy_s(view->placeUrl,s.placeUrl.c_str());
        strcpy_s(view->origin,s.origin.c_str());strcpy_s(view->id,s.id.c_str());
        group=CreateJobObjectA(nullptr,nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        check(group&&SetInformationJobObject(group,JobObjectExtendedLimitInformation,&limits,sizeof(limits)),"job isolation failed");
        char exe[MAX_PATH]{};
        DWORD length=GetModuleFileNameA(nullptr,exe,MAX_PATH);
        check(length>0&&length<MAX_PATH,"client path unavailable");
        string cwd(exe);cwd.resize(cwd.rfind('\\'));
        string cmd=string("\"")+exe+"\" -BaseUrl "+s.origin+" -Script \"return\"";
        string env;
        auto block=GetEnvironmentStringsA();
        check(block!=nullptr,"environment unavailable");
        for(char* p=block;*p;p+=strlen(p)+1)
            if(_strnicmp(p,"RCC_",4))env.append(p,strlen(p)+1);
        FreeEnvironmentStringsA(block);
        env+="RCC_GAME_CHANNEL=";env+=key;env.push_back(0);
        STARTUPINFOA si{sizeof(si)};
        check(CreateProcessA(exe,cmd.data(),nullptr,nullptr,FALSE,CREATE_SUSPENDED,
            env.data(),cwd.c_str(),&si,&pi)!=FALSE,"Studio launch failed");
        if(!AssignProcessToJobObject(group,pi.hProcess)){
            TerminateProcess(pi.hProcess,1);throw runtime_error("cannot isolate Studio");
        }
        check(ResumeThread(pi.hThread)!=DWORD(-1),"Studio resume failed");
    }
    void drain(Server& s){
        if(!view||InterlockedCompareExchange(&view->writing,1,0))return;
        unsigned total=(unsigned)view->count;
        if(total-cursor>capacity)cursor=total-capacity;
        char batch[capacity][512];
        unsigned n=0;
        while(cursor!=total){
            memcpy(batch[n],view->lines[cursor++%capacity],512);
            batch[n++][511]=0;
        }
        InterlockedExchange(&view->writing,0);
        for(unsigned i=0;i<n;++i)s.log(batch[i]);
    }
};
static void supervise(shared_ptr<Server> s){
    Process proc;
    try{
        auto timeout=GetTickCount64()+45000;
        proc.start(*s);
        for(;;){
            bool exited=WaitForSingleObject(proc.pi.hProcess,100)!=WAIT_TIMEOUT;
            lock_guard guard(registry);
            s->pid=proc.pi.dwProcessId;
            proc.drain(*s);
            auto now=GetTickCount64();
            s->expire(now);
            if(!s->active())break;
            if(exited||proc.view->state<0){
                if(exited)s->log("Studio exited");
                s->stop("failed");break;
            }
            if(s->status=="starting"){
                if(proc.view->state==1){s->status="running";s->log("Game Layout enabled, UDP port verified");}
                else if(now>=timeout){s->log("Startup timed out");s->stop("failed");break;}
            }
        }
    }catch(const exception& e){
        lock_guard guard(registry);
        s->log(e.what());if(s->active())s->stop("failed");
    }
    if(proc.group)TerminateJobObject(proc.group,0);
    if(proc.pi.hProcess)WaitForSingleObject(proc.pi.hProcess,5000);
    lock_guard guard(registry);
    s->finished=GetTickCount64();
}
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
static pair<int,string> control(string op,jobs::Object fields){
    using jobs::field;
    auto id=field<string>(fields,"jobId","");
    check(!id.empty()&&id.size()<=64&&id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")==string::npos,"invalid jobId");
    int ttl=300;
    if(op=="OpenJob"||op=="RenewJob"){
        ttl=field<int>(fields,"expirationInSeconds",op=="OpenJob"?300:0);
        check(ttl>=1&&ttl<=86400,"expirationInSeconds must be 1..86400");
    }
    auto s=make_shared<Server>();
    if(op=="OpenJob"){
        s->id=id;
        s->port=field<int>(fields,"port",0);
        s->place=field<int>(fields,"placeId",1);
        check(s->port>=1024&&s->port<=65535&&s->port!=64989&&s->port!=64990&&s->place>0,"invalid port or placeId");
        s->origin=origin(field<string>(fields,"baseUrl",""));
        s->placeOrigin=origin("","RCC_PLACE_ORIGIN",s->origin);
        s->placeUrl=field<string>(fields,"placeUrl","");
        validatePlace(s->placeUrl,s->placeOrigin);
    }
    check(fields.empty(),"unknown job field");
    lock_guard guard(registry);
    auto now=GetTickCount64();
    for(auto it=servers.begin();it!=servers.end();){
        auto& job=*it->second;
        job.expire(now);
        if(job.finished&&now-job.finished>=60000)it=servers.erase(it);
        else ++it;
    }
    auto found=servers.find(id);
    if(op=="OpenJob"){
        if(found!=servers.end())return {409,R"({"error":"jobId already used"})"};
        int count=0;
        for(auto& entry:servers)if(!entry.second->finished){
            ++count;
            if(entry.second->port==s->port)return {409,R"({"error":"port already assigned"})"};
        }
        if(count>=4||servers.size()>=128)return {503,R"({"error":"job capacity reached"})"};
        s->deadline=now+ttl*1000ull;
        s->log("OpenJob");
        servers.emplace(id,s);
        try{thread(supervise,s).detach();}catch(...){servers.erase(id);throw;}
        return {202,s->json()};
    }
    if(found==servers.end())return {404,R"({"error":"unknown jobId"})"};
    s=found->second;
    if(op=="GetJob")return {200,s->json()};
    if(!s->active())return {409,s->json()};
    if(op=="CloseJob")s->stop("closed");
    else {s->deadline=now+ttl*1000ull;s->log("RenewJob");}
    return {200,s->json()};
}
}
