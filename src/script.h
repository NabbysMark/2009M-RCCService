#pragma once
#include <cmath>
#include <map>
#include <cctype>
#include <array>
#include <string_view>

struct RenderPart {
    double xyz[3]{},size[3]{4,1,2},transparency=0;
    int color=194;
    bool attached=false;
};
struct Job {
    string appearance,assetUrl;
    int w=0,h=0;
    bool sky=false,player=false,model=false;
    char place[100]{};
    int delay=0;
    bool camera=false;
    double view[6]{};
    vector<RenderPart> parts;
};

// The wire language describes a scene. It never becomes document script text.
// Keep all symbols and control flow local to one request.
namespace request {
struct Reader {
    vector<string> t;
    size_t i=0;
    unsigned budget=100000;
    Job j;
    struct Function {vector<string> args;size_t begin,end;};
    map<string,Function> functions;
    map<string,double> numbers;
    map<string,bool> flags;
    map<string,size_t> parts;
    string player;
    bool focus=false;
    using Vec=array<double,3>;
    map<string,Vec> vectors;
    explicit Reader(const string& s){
        size_t k=0;
        while(k<s.size()){
            unsigned char c=s[k];
            if(isspace(c)){++k;continue;}
            if(s.compare(k,2,"--")==0){k=s.find('\n',k);continue;}
            size_t a=k++;
            if(isalpha(c)||c=='_'){
                while(k<s.size()&&(isalnum((unsigned char)s[k])||s[k]=='_'))++k;
                check(k-a<=96,"identifier too long");
            }else if(isdigit(c)||(c=='.'&&k<s.size()&&isdigit((unsigned char)s[k]))){
                while(k<s.size()&&isdigit((unsigned char)s[k]))++k;
                if(c!='.'&&k<s.size()&&s[k]=='.'){++k;while(k<s.size()&&isdigit((unsigned char)s[k]))++k;}
                if(k<s.size()&&(s[k]=='e'||s[k]=='E')){
                    ++k;if(k<s.size()&&(s[k]=='+'||s[k]=='-'))++k;
                    check(k<s.size()&&isdigit((unsigned char)s[k]),"invalid exponent");
                    while(k<s.size()&&isdigit((unsigned char)s[k]))++k;
                }
                check(k-a<=40,"number too long");
            }else if(c=='\''||c=='"'){
                while(k<s.size()&&s[k]!=c)++k;
                check(k<s.size()&&k-a<=128,"invalid quoted value");++k;
            }else{
                check(c&&strchr("+-*/%().,:;=<>~",c),"unsupported script token");
                if(k<s.size()&&strchr("=<>~",c)&&s[k]=='=')++k;
            }
            t.push_back(s.substr(a,k-a));
            check(t.size()<=12000,"too many tokens");
        }
        t.emplace_back();
    }
    void step(){check(budget--!=0,"render request exceeds operation limit");}
    const string& peek(){return t.at(i);}
    string pop(){step();check(!peek().empty(),"unexpected end of request");return t[i++];}
    bool take(const char* x){if(peek()!=x)return false;pop();return true;}
    void need(const char* x){if(!take(x))throw runtime_error(string("expected ")+x+" near "+peek());}
    string name(){auto s=pop();check(isalpha((unsigned char)s[0])||s[0]=='_', "identifier expected");return s;}
    string literal(){auto s=pop();check(s[0]=='\''||s[0]=='"',"quoted text expected");return s.substr(1,s.size()-2);}
    static int integer(double n,int lo,int hi){
        check(n>=lo&&n<=hi&&floor(n)==n,"integer out of range");return int(n);
    }
    double expr(int precedence=0,int depth=0){
        check(depth<32,"expression nested too deeply");
        double n;
        if(take("(")){n=expr(0,depth+1);need(")");}
        else if(take("-"))n=-expr(3,depth+1);
        else if(take("math")){
            need(".");auto op=name();need("(");double x=expr(0,depth+1);
            if(op=="floor")n=floor(x);else if(op=="ceil")n=ceil(x);else if(op=="abs")n=fabs(x);
            else if(op=="min"||op=="max"){need(",");double y=expr(0,depth+1);n=op=="min"?min(x,y):max(x,y);}
            else throw runtime_error("unsupported math function");
            need(")");
        }else{
            auto s=pop();auto v=numbers.find(s);
            if(v!=numbers.end())n=v->second;
            else{char* end=nullptr;n=strtod(s.c_str(),&end);check(end!=s.c_str()&&!*end,"number or numeric variable expected");}
        }
        for(;;){
            auto& op=peek();
            int p=op=="+"||op=="-"?1:op=="*"||op=="/"||op=="%"?2:0;
            if(p<=precedence)break;
            char c=pop()[0];double r=expr(p,depth+1);
            if(c=='+')n+=r;else if(c=='-')n-=r;else if(c=='*')n*=r;
            else{check(r!=0,"division by zero");n=c=='/'?n/r:n-floor(n/r)*r;}
        }
        check(isfinite(n)&&abs(n)<=1e12,"invalid numeric result");return n;
    }
    bool boolean(){
        bool invert=false;while(take("not"))invert=!invert;
        bool value;
        if(take("true"))value=true;
        else if(take("false"))value=false;
        else if(flags.count(peek()))value=flags.at(pop());
        else{
            double a=expr();auto op=pop();double b=expr();
            if(op=="==")value=a==b;else if(op=="~=")value=a!=b;
            else if(op=="<")value=a<b;else if(op==">")value=a>b;
            else if(op=="<=")value=a<=b;else if(op==">=")value=a>=b;
            else throw runtime_error("boolean expected");
        }
        return value!=invert;
    }
    Vec triple(){
        double a=expr();need(",");double b=expr();need(",");double c=expr();
        check(max({abs(a),abs(b),abs(c)})<=1000000,"invalid position");
        return {a,b,c};
    }
    Vec vec(){
        if(vectors.count(peek()))return vectors.at(pop());
        need("Vector3");need(".");need("new");need("(");
        if(take(")"))return {};
        auto v=triple();need(")");return v;
    }
    void point(Vec v,bool target){copy(v.begin(),v.end(),j.view+(target?3:0));if(target)focus=true;else j.camera=true;}
    void view(){
        need(".");need("CurrentCamera");need(".");string prop=name();
        check(prop=="CFrame"||prop=="CoordinateFrame"||prop=="Focus","unsupported camera property");
        need("=");need("CFrame");need(".");if(!take("new"))need("lookAt");need("(");
        if(peek()=="Vector3"||vectors.count(peek())){
            point(vec(),prop=="Focus");if(take(","))point(vec(),true);
        }else point(triple(),prop=="Focus");
        need(")");
    }
    void assign(const string& id){
        if(take("game")){
            need(".");need("Players");need(":");need("CreateLocalPlayer");need("(");
            integer(expr(),0,0);need(")");player=id;return;
        }
        if(take("Instance")){
            need(".");need("new");need("(");check(literal()=="Part","only Part is supported");
            check(j.parts.size()<256,"too many parts");parts[id]=j.parts.size();j.parts.emplace_back();
            if(take(",")){need("workspace");j.parts.back().attached=true;}need(")");return;
        }
        if(peek()=="Vector3"){vectors[id]=vec();return;}
        if(peek()=="true"||peek()=="false"||peek()=="not"){flags[id]=boolean();return;}
        numbers[id]=expr();
    }
    void property(RenderPart& p){
        need(".");string prop=name();need("=");
        if(prop=="Parent"){need("workspace");p.attached=true;}
        else if(prop=="Anchored"){check(boolean(),"only anchored parts are supported");}
        else if(prop=="Size"||prop=="Position"||prop=="CFrame"){
            Vec v;
            if(prop=="CFrame"){need("CFrame");need(".");need("new");need("(");v=triple();need(")");}
            else v=vec();
            if(prop=="Size")for(double x:v)check(x>0&&x<=2048,"invalid part size");
            copy(v.begin(),v.end(),prop=="Size"?p.size:p.xyz);
        }else if(prop=="BrickColor"){
            bool ctor=take("BrickColor");if(ctor){need(".");need("new");need("(");}
            p.color=integer(expr(),1,1032);if(ctor)need(")");
        }else if(prop=="Transparency"){
            p.transparency=expr();check(p.transparency>=0&&p.transparency<=1,"invalid transparency");
        }else throw runtime_error("unsupported part property");
    }
    size_t blockEnd(size_t start,size_t* alternative=nullptr){
        int n=0;
        for(auto k=start;k<t.size();k++){
            step();auto& s=t[k];
            if(s=="for"||s=="if"||s=="function")++n;
            if(s=="else"&&n==0&&alternative)*alternative=k;
            if(s=="end"&&n--==0)return k;
        }
        throw runtime_error("missing end");
    }
    void block(size_t limit,int depth){
        check(depth<=12,"block nesting limit exceeded");
        while(i<limit&&!j.w){
            if(take(";"))continue;
            if(take("if")){
                bool yes=boolean();need("then");size_t alt=0,end=blockEnd(i,&alt);
                if(yes)block(alt?alt:end,depth+1);
                else if(alt){i=alt+1;block(end,depth+1);}
                i=end+1;continue;
            }
            if(take("for")){
                auto id=name();need("=");double lo=expr();need(",");double hi=expr(),inc=1;
                if(take(","))inc=expr();need("do");check(inc!=0,"zero step");
                auto begin=i,end=blockEnd(i);
                for(double x=lo;!j.w&&(inc>0?x<=hi:x>=hi);x+=inc){
                    step();numbers[id]=x;i=begin;block(end,depth+1);
                }
                i=end+1;continue;
            }
            bool local=take("local");
            if(take("function")){
                check(!depth,"nested function declaration");
                auto id=name();Function f{};need("(");
                if(!take(")")){do{f.args.push_back(name());}while(take(","));need(")");}
                f.begin=i;f.end=blockEnd(i);i=f.end+1;functions[id]=move(f);continue;
            }
            take("return");
            auto id=name();
            if(local||peek()=="="){need("=");assign(id);continue;}
            if(id=="render"){
                need("(");int w=integer(expr(),1,2048);need(",");int h=integer(expr(),1,2048);
                need(",");j.sky=boolean();need(")");j.w=w;j.h=h;
            }else if(id=="game"){
                if(take(".")){need("Workspace");view();continue;}
                need(":");need("Load");need("(");auto path=literal();need(")");
                check(!j.place[0]&&path.size()>=17&&path.size()<=112&&path.compare(0,11,"rbxasset://")==0&&path.substr(path.size()-5)==".rbxl","expected rbxasset://Name.rbxl");
                auto stem=path.substr(11,path.size()-16);
                check(stem.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_ -")==string::npos&&stem.front()!=' '&&stem.front()!='-',"invalid place name");
                strcpy_s(j.place,stem.c_str());
            }else if(id==player){need(":");need("LoadCharacter");need("(");need(")");j.player=true;}
            else if(id=="workspace")view();
            else if(id=="setCamera"){need("(");point(triple(),false);need(",");point(triple(),true);need(")");}
            else if(id=="wait"){
                need("(");double seconds=peek()==")"?1./30.:expr();need(")");
                check(seconds>=0&&seconds<=5&&j.delay+int(seconds*1000)<=5000,"wait limit exceeded");j.delay+=int(seconds*1000);
            }else if(parts.count(id))property(j.parts.at(parts.at(id)));
            else if(functions.count(id)){
                auto& f=functions.at(id);need("(");vector<double> vals;
                if(!take(")")){do{vals.push_back(expr());}while(take(","));need(")");}
                check(vals.size()==f.args.size(),"wrong function argument count");
                auto resume=i;
                vector<pair<string,double>> saved;
                for(size_t k=0;k<vals.size();++k){auto& a=f.args[k];saved.emplace_back(a,numbers[a]);numbers[a]=vals[k];}
                i=f.begin;block(f.end,depth+1);i=resume;
                for(auto& a:saved)numbers[a.first]=a.second;
            }else throw runtime_error("unsupported render statement: "+id);
        }
    }
    Job read(){
        block(t.size()-1,0);check(j.w!=0,"missing render call");
        check(!j.camera||focus,"camera target required");
        j.parts.erase(remove_if(j.parts.begin(),j.parts.end(),[](auto& p){return !p.attached;}),j.parts.end());
        return move(j);
    }
};
}
inline Job parse(const string& s){return request::Reader(s).read();}
