#pragma once
#include "common.h"
#include "place_source.h"
#include <d3d9.h>
#include <detours.h>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <chrono>
using namespace chrono_literals;
static mutex lockFrame;
static condition_variable ready;
static Frame frame;
static bool requested=false;
static unsigned framesToSkip=0;
static HWND requestedView=nullptr;
static HWND mainWindow;
static atomic<HWND> viewport;
static ULONGLONG launchTick=0;
static atomic<ULONGLONG> firstFrameMs{0};
static bool viewportReady(){
    HWND v=viewport.load();
    return v&&IsWindowVisible(v)&&!IsIconic(GetAncestor(v,GA_ROOT));
}
static HRESULT (WINAPI *endScene)(IDirect3DDevice9*);
static void capture(IDirect3DDevice9* dev){
    ComPtr<IDirect3DSwapChain9> chain;
    D3DPRESENT_PARAMETERS pp{};
    if(FAILED(dev->GetSwapChain(0,&chain))||FAILED(chain->GetPresentParameters(&pp)))return;
    HWND view=pp.hDeviceWindow;
    if(!view){D3DDEVICE_CREATION_PARAMETERS cp{};dev->GetCreationParameters(&cp);view=cp.hFocusWindow;}
    if(!view||!IsWindowVisible(view))return;
    if(!viewport.exchange(view)){
        firstFrameMs=GetTickCount64()-launchTick;
    }
    unique_lock guard(lockFrame,try_to_lock);
    if(!guard||!requested||GetAncestor(view,GA_ROOT)!=mainWindow)return;
    if(requestedView&&view!=requestedView)return;
    if(framesToSkip){--framesToSkip;return;}
    ComPtr<IDirect3DSurface9> back,resolved,copy;
    D3DSURFACE_DESC d{};
    if(FAILED(chain->GetBackBuffer(0,D3DBACKBUFFER_TYPE_MONO,&back))||FAILED(back->GetDesc(&d)))return;
    if(d.Width>8192||d.Height>8192||!d.Width||!d.Height||
       (d.Format!=D3DFMT_X8R8G8B8&&d.Format!=D3DFMT_A8R8G8B8))return;
    if(d.MultiSampleType!=D3DMULTISAMPLE_NONE){
        if(FAILED(dev->CreateRenderTarget(d.Width,d.Height,d.Format,D3DMULTISAMPLE_NONE,0,FALSE,&resolved,nullptr))||
           FAILED(dev->StretchRect(back.Get(),nullptr,resolved.Get(),nullptr,D3DTEXF_NONE)))return;
        back=resolved;
    }
    if(FAILED(dev->CreateOffscreenPlainSurface(d.Width,d.Height,d.Format,D3DPOOL_SYSTEMMEM,&copy,nullptr))||
       FAILED(dev->GetRenderTargetData(back.Get(),copy.Get())))return;
    Frame result{(int)d.Width,(int)d.Height,vector<DWORD>(d.Width*d.Height)};
    D3DLOCKED_RECT rect{};
    if(FAILED(copy->LockRect(&rect,nullptr,D3DLOCK_READONLY)))return;
    for(UINT y=0;y<d.Height;y++)memcpy(result.pixels.data()+y*d.Width,(BYTE*)rect.pBits+y*rect.Pitch,d.Width*4);
    copy->UnlockRect();
    frame=move(result);requested=false;ready.notify_one();
}
static HRESULT WINAPI onEndScene(IDirect3DDevice9* dev){
    HRESULT hr=endScene(dev);
    if(SUCCEEDED(hr)){try{capture(dev);}catch(...){}}
    return hr;
}
using Handler=void(__thiscall*)(void*);
static Handler layout,script;
static atomic<int> action; // 1 enter layout, 2 restore, 3 player, 4 add, 5 restore, 6 remove, 7 detach
using DrawGui=unsigned(__thiscall*)(void*,void*);
static DrawGui drawGui;
static atomic<bool> suppressGui{false};
static unsigned __fastcall onDrawGui(void* root,void*,void* context){
    if(suppressGui.load())return 0;
    return drawGui(root,context);
}
static atomic<bool> changed,handled,scriptReached;
static void __fastcall onLayout(void* self,void*){
    int op=action.load();
    if(op!=1&&op!=2){layout(self);return;}
    bool before=*((BYTE*)self+0x108)!=0;
    if(before!=(op==1))layout(self);
    bool after=*((BYTE*)self+0x108)!=0;
    if(op==1) changed=!before&&after;
    handled=after==(op==1);
}
struct VC90String {DWORD words[7];};
using Construct=void(__thiscall*)(VC90String*,const char*);
using Execute=int(__thiscall*)(void*,VC90String);
static Construct construct;
static Execute execute;
static string sceneCommand;
static void __fastcall onScript(void* self,void*){
    const char* source=nullptr;
    switch(action.load()){
    case 11:
    case 10: source=sceneCommand.c_str();break;
    case 3: source=R"lua(
local state=_G.RCC_RenderState_6947
local players=game.Players
local p=players.LocalPlayer
if p and p.Character and p.Character.Parent then error('Place already has a character') end
local world=game.Workspace
local before={}
for _,item in ipairs(world:GetChildren()) do before[item]=true end
state.player=p or players:CreateLocalPlayer(0)
if p then pcall(function() state.appearance=p.CharacterAppearance end) end
if state.appearanceUrl then state.player.CharacterAppearance=state.appearanceUrl end
state.inventory={}
for _,item in ipairs(state.player:GetChildren()) do
    if item.className=='Backpack' then
        for _,tool in ipairs(item:GetChildren()) do state.inventory[tool]=true end
    end
end
local ok,why=pcall(function() state.player:LoadCharacter() end)
for _,item in ipairs(world:GetChildren()) do
    if not before[item] and item~=world.CurrentCamera then
        state.created[#state.created+1]=item
    end
end
if not ok then error(why) end
)lua";break;
    case 8: source=R"lua(
if _G.RCC_RenderState_6947 then error('Unfinished render') end
local camera=game.Workspace.CurrentCamera
local state={created={},camera=camera}
-- Only the current RCC document job owns this function and its scene.
local function render(width,height,hideSky)
    assert(type(width)=='number' and width%1==0 and width>=1 and width<=2048)
    assert(type(height)=='number' and height%1==0 and height>=1 and height<=2048)
    assert(type(hideSky)=='boolean' and not state.submitted)
    if state.prepareScene then state.prepareScene() end
    if hideSky then state.prepareSky() end
    state.width=width
    state.height=height
    state.submitted=true
end
state.render=render
if camera then
    for _,field in ipairs({'CameraType','CameraSubject','Focus','CoordinateFrame'}) do
        local ok,value=pcall(function() return camera[field] end)
        if ok then state[#state+1]={field,value} end
    end
end
_G.RCC_RenderState_6947=state
)lua";break;
    case 9: source=R"lua(
local state=_G.RCC_RenderState_6947
if not state then error('Render state unavailable') end
if state.parts then state.parts:Remove() state.parts=nil end
if state.scene then
    state.scene:Remove()
    state.scene=nil
end
local p=state.player
if p then
    -- Reset the appearance before the next LoadCharacter. Preserve a manual
    -- document's pre-existing appearance when it had one.
    pcall(function() p.CharacterAppearance=state.appearance or '' end)
    local model=p.Character
    if model and model.Parent then model:Remove() end
    for _,item in ipairs(state.created) do
        if item.Parent==game.Workspace then item:Remove() end
    end
    -- Inspect the Backpack at cleanup so tools arriving after LoadCharacter
    -- returns are included as well.
    for _,bag in ipairs(p:GetChildren()) do
        if bag.className=='Backpack' then
            for _,tool in ipairs(bag:GetChildren()) do
                if not state.inventory[tool] then tool:Remove() end
            end
        end
    end
    -- This client only allows one local player per document. Keep the
    -- player slot, but release its avatar and the objects just created.
    pcall(function() p.Character=nil end)
    state.player=nil
end
if state.camera then
    for _,entry in ipairs(state) do
        pcall(function() state.camera[entry[1]]=entry[2] end)
    end
end
_G.RCC_RenderState_6947=nil
)lua";break;
    case 4: source=R"lua(
_G.RCC_RenderState_6947.prepareSky=function()
local light=game.Lighting
local ok,key=pcall(function()
    local root=game:GetObjects('rbxasset://purplesky.rbxm')[1]
    if root.className=='Sky' then return root end
    for _,child in ipairs(root:GetChildren()) do
        if child.className=='Sky' then return child end
    end
end)
if not ok or not key then
    key=Instance.new('Sky')
    local face='rbxasset://textures/rcc-key.png'
    key.SkyboxBk=face
    key.SkyboxDn=face
    key.SkyboxFt=face
    key.SkyboxLf=face
    key.SkyboxRt=face
    key.SkyboxUp=face
end
key.CelestialBodiesShown=false
key.StarCount=0
key.Name='RCC_KeySky_6947'
local old=light:GetChildren()
key.Parent=light
for _,item in ipairs(old) do
    if item.className=='Sky' then item.Parent=key end
end
end
)lua";break;
    case 5: source=R"lua(
local light=game.Lighting
for _,key in ipairs(light:GetChildren()) do
    if key.Name=='RCC_KeySky_6947' and key.className=='Sky' then
        for _,item in ipairs(key:GetChildren()) do item.Parent=light end
    end
end
)lua";break;
    case 6: source=R"lua(
for _,key in ipairs(game.Lighting:GetChildren()) do
    if key.Name=='RCC_KeySky_6947' and key.className=='Sky' then
        if #key:GetChildren()~=0 then error('Sky still contains children') end
        key:Remove()
    end
end
)lua";break;
    case 7: source=R"lua(
for _,key in ipairs(game.Lighting:GetChildren()) do
    if key.Name=='RCC_KeySky_6947' and key.className=='Sky' then
        if #key:GetChildren()~=0 then error('Sky still contains children') end
        key.Parent=nil
    end
end
)lua";break;
    default:script(self);return;
    }
    // The VC90 callee destroys its by-value argument. Transfer ownership once.
    scriptReached=true;
    VC90String s{};
    construct(&s,source);
    handled=execute(self,s)!=0;
}
static void install(bool captureFrames=true){
    auto base=(BYTE*)GetModuleHandleA(nullptr);
    drawGui=(DrawGui)(base+0x209000);
    layout=(Handler)(base+0x2aaf0);script=(Handler)(base+0x545e0);execute=(Execute)(base+0x533d0);
    construct=(Construct)GetProcAddress(GetModuleHandleA("msvcp90.dll"),
        "??0?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@QAE@PBD@Z");
    check(construct!=nullptr,"VC90 string constructor unavailable");
    if(captureFrames){
        ComPtr<IDirect3D9> api;api.Attach(Direct3DCreate9(D3D_SDK_VERSION));
        check(api.Get()!=nullptr,"D3D9 unavailable");
        HWND dummy=CreateWindowA("STATIC","",WS_POPUP,0,0,8,8,nullptr,nullptr,GetModuleHandle(nullptr),nullptr);
        D3DPRESENT_PARAMETERS pp{};
        pp.Windowed=TRUE;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;pp.hDeviceWindow=dummy;
        ComPtr<IDirect3DDevice9> dev;
        HRESULT hr=api->CreateDevice(0,D3DDEVTYPE_HAL,dummy,D3DCREATE_SOFTWARE_VERTEXPROCESSING,&pp,&dev);
        if(SUCCEEDED(hr))endScene=(decltype(endScene))(*(void***)dev.Get())[42];
        dev.Reset();DestroyWindow(dummy);
        check(endScene!=nullptr,"D3D9 device unavailable");
    }
    check(!DetourTransactionBegin(),"transaction failed");
    if(DetourUpdateThread(GetCurrentThread())||
       (captureFrames&&DetourAttach((PVOID*)&endScene,onEndScene))||
       DetourAttach((PVOID*)&drawGui,onDrawGui)||
       DetourAttach((PVOID*)&layout,onLayout)||DetourAttach((PVOID*)&script,onScript)){
        DetourTransactionAbort();throw runtime_error("attach failed");
    }
    check(!DetourTransactionCommit(),"commit failed");
}
static bool command(int op){
    handled=false;scriptReached=false;action=op;
    SendMessageA(mainWindow,WM_COMMAND,op>=3?0x80f1:0x80f5,0);
    action=0;
    if(op>=3){
        const char* label=op==3?"Player":op==4?"Pink screen setup":
            op==5?"Restore original skies":op==6?"Remove pink screen":op==7?"Detach pink screen":
            op==8?"Save render state":op==10?"Prepare scene":op==11?"Client Lua render":"Clear render objects and restore camera";
        report("[RCC] %s: %s\n",label,!scriptReached?"Studio did not route Execute Script":
            handled?"dispatched":"document rejected script");
    }
    return handled;
}
// Only the serial request worker owns this flag.
static bool cleanupPending=false;
static bool cleanupSky(){
    if(!command(5))return false;
    if(!command(6)&&!command(7))return false;
    cleanupPending=false;
    return true;
}
struct Restore {
    bool sky=false;
    WINDOWPLACEMENT saved{sizeof(WINDOWPLACEMENT)};
    Restore(){check(GetWindowPlacement(mainWindow,&saved)!=0,"no placement");changed=false;}
    void prepare(bool hideSky,int width=400,int height=400){
        // Studio routes Execute Script through the active document in edit layout.
        if(hideSky){
            bool ok=command(4);
            sky=scriptReached.load();
            check(ok,sky?"Studio rejected sky setup":"sky setup did not reach the Studio document");
        }
        // The document dispatcher returns success only after Lua accepts this frame.
        sceneCommand="local render=_G.RCC_RenderState_6947.render\nrender("+
            to_string(width)+","+to_string(height)+","+(hideSky?"true":"false")+")";
        check(command(11),"client Lua render failed");
        check(command(1),"Game Layout unavailable");
    }
    ~Restore(){
        if(changed&&!command(2))reportLine("[RCC] Layout restoration failed");
        SetWindowPlacement(mainWindow,&saved);
        if(sky){
            cleanupPending=true;
            if(!cleanupSky()){
                Sleep(200);
                if(!cleanupSky())reportLine("[RCC] Sky cleanup incomplete. Will retry before next render.");
            }
        }
    }
};
static void sizeAndFrame(HWND view,int width,int height,bool hideSky){
    RECT r{},c{};
    check(GetWindowRect(mainWindow,&r)&&GetClientRect(view,&c),"missing viewport");
    auto resize=[&](SIZE size){
        check(SetWindowPos(mainWindow,nullptr,0,0,size.cx+r.right-r.left-c.right,size.cy+r.bottom-r.top-c.bottom,
            SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE)!=0,"resize failed");
    };
    SIZE wanted=captureSize(width,height);
    resize(wanted);
    // When Windows caps one dimension, reduce the other before Thumbnail View.
    check(GetClientRect(view,&c)&&GetWindowRect(mainWindow,&r),"missing resized viewport");
    if(c.right>0&&c.bottom>0&&(c.right<wanted.cx||c.bottom<wanted.cy))
        resize(captureSize(width,height,c.right,c.bottom));
    // Send synchronously, then count completed frames from the render viewport.
    if(hideSky){
        SendMessageA(mainWindow,WM_COMMAND,0x80D7,0);
        reportLine("[RCC] Thumbnail View command sent");
    }
}
static bool statePending=false;
static bool resetState(){
    if(!statePending)return true;
    if(!command(9))return false;
    statePending=false;
    return true;
}
struct RenderState {
    void begin(bool player,bool sky,const string& appearance={}){
        if(!player&&!sky)return;
        check(command(8),"cannot save render state");
        statePending=true;
        if(player){
            if(!appearance.empty()){
                // Only origin-checked, quote-free URL data may cross into the document.
                check(appearance.find_first_of("'\\\r\n")==string::npos,"invalid appearance URL");
                sceneCommand="_G.RCC_RenderState_6947.appearanceUrl='"+appearance+"'";
                check(command(10),"appearance setup failed");
            }
            check(command(3),"avatar setup failed or place already has a character");
        }
    }
    ~RenderState(){
        if(!resetState())reportLine("[RCC] Cleanup pending. Next request will retry.");
    }
};
static Frame render(int width,int height,bool hideSky,bool avatar){
    suppressGui=true;
    Restore restore;
    if(IsZoomed(mainWindow))ShowWindow(mainWindow,SW_RESTORE);
    restore.prepare(hideSky,width,height);
    HWND view=viewport.load();
    sizeAndFrame(view,width,height,hideSky);
    unique_lock guard(lockFrame);
    requestedView=view;
    framesToSkip=avatar||hideSky?5:3;
    requested=true;
    InvalidateRect(view,nullptr,FALSE);
    if(!ready.wait_for(guard,5s,[]{return !requested;})){
        requested=false;throw runtime_error("D3D9 frame timed out");
    }
    return move(frame);
}
static string run(Job j){
    HWND v=viewport.load();
    if(!v||!IsWindowVisible(v)){
        reportLine("[RCC] Waiting up to 5 seconds for a visible D3D9 place");
        for(int i=0;i<50&&(!v||!IsWindowVisible(v));++i){
            Sleep(100);
            v=viewport.load();
        }
    }
    check(v&&IsWindowVisible(v),"no visible D3D9 viewport after 5 seconds. Open a place with Ctrl+N");
    mainWindow=GetAncestor(v,GA_ROOT);
    check(mainWindow&&!IsIconic(mainWindow),"restore Studio first");
    if(cleanupPending)check(cleanupSky(),"previous sky cleanup still pending");
    check(resetState(),"previous render cleanup still pending");
    places::TemporaryModel model;
    if(!j.assetUrl.empty())model.prepare(j);
    RenderState state;
    state.begin(j.player,true,j.appearance);
    if(j.place[0]||j.camera||!j.parts.empty()){
        sceneCommand="local state=_G.RCC_RenderState_6947\nlocal cam=game.Workspace.CurrentCamera\n";
        if(j.place[0]){
            // Only the validated ASCII asset stem crosses into the fixed scene loader.
            sceneCommand+="local scene=game:GetObjects('rbxasset://RCCPlaces/"+string(j.place)+".rbxm')[1]\n";
            sceneCommand+=j.model?"assert(scene)\n":"assert(scene and scene.className=='Model')\n";
            sceneCommand+="state.scene=scene";
            check(command(10),"GetObjects failed to load prepared place or model");
            sceneCommand=R"lua(
local scene=_G.RCC_RenderState_6947.scene
scene.Parent=game.Workspace
)lua";
            check(command(10),"could not parent scene to Workspace");
            sceneCommand=R"lua(
local scene=_G.RCC_RenderState_6947.scene
local cam=game.Workspace.CurrentCamera
for _,item in ipairs(scene:GetChildren()) do
    if item.className=='Camera' then
        cam.CameraType=item.CameraType
        cam.Focus=item.Focus
        cam.CoordinateFrame=item.CoordinateFrame
        break
    end
end
)lua";
        }
        if(!j.parts.empty()){
            sceneCommand+="local group=Instance.new('Model')\n_G.RCC_RenderState_6947.parts=group\ngroup.Parent=game.Workspace\n";
            for(const auto& p:j.parts){
                char line[512];
                sprintf_s(line,"do local p=Instance.new('Part') p.Anchored=true p.Size=Vector3.new(%.9g,%.9g,%.9g) p.BrickColor=BrickColor.new(%d) p.Transparency=%.9g p.CFrame=CFrame.new(%.9g,%.9g,%.9g) p.Parent=group end\n",
                    p.size[0],p.size[1],p.size[2],p.color,p.transparency,p.xyz[0],p.xyz[1],p.xyz[2]);
                sceneCommand+=line;
            }
        }
        if(j.camera){
            char line[512];
            sprintf_s(line,"cam.CameraType=0\nlocal pos=Vector3.new(%.9g,%.9g,%.9g)\nlocal target=Vector3.new(%.9g,%.9g,%.9g)\ncam.Focus=CFrame.new(target)\ncam.CoordinateFrame=CFrame.new(pos,target)\n",
                j.view[0],j.view[1],j.view[2],j.view[3],j.view[4],j.view[5]);
            sceneCommand+=line;
        }
        sceneCommand="_G.RCC_RenderState_6947.prepareScene=function()\n"+sceneCommand+"\nend";
        check(command(10),"scene parts or camera setup failed");
    }
    if(j.delay)Sleep(j.delay);
    Frame f=render(j.w,j.h,j.sky,j.player);
    check(resetState(),"render cleanup failed");
    check(!cleanupPending,"sky cleanup failed");
    return png(f,j);
}
