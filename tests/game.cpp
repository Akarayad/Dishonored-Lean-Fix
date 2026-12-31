/* usage: game.exe <frames> [aa] [full] [small] [excl] [fps=N]
 * Fake game: same D3D9 pattern as Dishonored (existing IDirect3D9, pure device, managed textures, FP16 resolve, FXAA draw, HUD). */
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include "camera.h"
#include "fxaa.h"
#include "dm.h"
#define CK(x) do{HRESULT h_=(x); if(FAILED(h_)){printf("FAIL line %d: %s = 0x%08lX\n",__LINE__,#x,h_);fflush(stdout);ExitProcess(1);} }while(0)
static unsigned readPx(IDirect3DDevice9*d,int x,int y){ IDirect3DSurface9*bb,*sm; D3DSURFACE_DESC q; CK(d->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,&bb)); bb->GetDesc(&q); CK(d->CreateOffscreenPlainSurface(q.Width,q.Height,q.Format,D3DPOOL_SYSTEMMEM,&sm,0)); CK(d->GetRenderTargetData(bb,sm)); D3DLOCKED_RECT l; CK(sm->LockRect(&l,0,D3DLOCK_READONLY)); unsigned v=((unsigned*)((char*)l.pBits+y*l.Pitch))[x]; sm->UnlockRect(); sm->Release(); bb->Release(); return v&0xFFFFFF; }
static bool has(int c,char**v,const char*s){ for(int i=2;i<c;i++)if(!strcmp(v[i],s))return true; return false; }
static void pump(DWORD ms){ DWORD t=GetTickCount(); do{ MSG m; while(PeekMessage(&m,0,0,0,PM_REMOVE))DispatchMessage(&m); Sleep(5);}while(GetTickCount()-t<ms); }
static bool windowed(IDirect3DDevice9*d){ IDirect3DSwapChain9*s; D3DPRESENT_PARAMETERS q; CK(d->GetSwapChain(0,&s)); CK(s->GetPresentParameters(&q)); s->Release(); return q.Windowed; }
int main(int argc,char**argv){
    setvbuf(stdout,0,_IONBF,0); bool full=has(argc,argv,"full"),small_=has(argc,argv,"small"),excl=has(argc,argv,"excl")||small_; int fps=0; for(int i=2;i<argc;i++)sscanf(argv[i],"fps=%d",&fps);
    DEVMODEW desk={}; desk.dmSize=sizeof desk; EnumDisplaySettingsW(0,ENUM_CURRENT_SETTINGS,&desk);
    const UINT W=full&&!small_?desk.dmPelsWidth:640,H=full?(small_?480:desk.dmPelsHeight):360; printf("desktop %lux%lu, game %ux%u\n",desk.dmPelsWidth,desk.dmPelsHeight,W,H);
    HWND w=CreateWindowA("STATIC","t",WS_VISIBLE|WS_POPUP,0,0,W,H,0,0,0,0);
    IDirect3D9*d3d=Direct3DCreate9(D3D_SDK_VERSION); if(!d3d){puts("FAIL no d3d9");return 1;}
    BYTE*base=(BYTE*)VirtualAlloc(0,0x1100000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE); static void*rhi[2]; rhi[1]=d3d; *(void**)(base+0x103EC78)=rhi;
    /* just enough of the game's image for its checks: headers, and the code that reads the renderer pointer */
    IMAGE_DOS_HEADER*dos=(IMAGE_DOS_HEADER*)base; dos->e_magic=IMAGE_DOS_SIGNATURE; dos->e_lfanew=0x80; IMAGE_NT_HEADERS32*nt=(IMAGE_NT_HEADERS32*)(base+0x80); nt->Signature=IMAGE_NT_SIGNATURE; nt->OptionalHeader.SizeOfImage=0x1100000;
    BYTE code[]={0x8B,0x0D,0,0,0,0,0x8B,0x01,0x8B,0x80,0xF0,0x01,0,0,0x8D,0x55,0x0C}; *(void**)(code+2)=base+0x103EC78; memcpy(base+0x5C5BBC,code,sizeof code);
    dm_init(GetModuleHandle(0),base);
    D3DPRESENT_PARAMETERS pp={}; pp.BackBufferWidth=W;pp.BackBufferHeight=H;pp.BackBufferFormat=D3DFMT_A8R8G8B8;pp.BackBufferCount=1;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;pp.hDeviceWindow=w;pp.Windowed=!full;pp.PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE;
    IDirect3DDevice9*d=0; if(small_){ /* the test screen may have only one mode; a window of this size would always work, so this error proves exclusive was asked for */
        HRESULT hr=d3d->CreateDevice(0,D3DDEVTYPE_HAL,w,0x152,&pp,&d); if(hr==D3DERR_NOTAVAILABLE){ D3DPRESENT_PARAMETERS q=pp; q.Windowed=TRUE; puts("PASS other resolution: exclusive fullscreen was requested (this screen has no such mode)"); CK(d3d->CreateDevice(0,D3DDEVTYPE_HAL,w,0x152,&q,&d)); puts("PASS the same size works as a window"); return 0; } CK(hr); d->Release(); }
    CK(d3d->CreateDevice(0,D3DDEVTYPE_HAL,w,0x152,&pp,&d));
    if(full){ printf("%s real mode windowed %d (want %d)\n",windowed(d)==!excl?"PASS":"FAIL",windowed(d),!excl); printf("%s the game still believes it is fullscreen\n",!pp.Windowed?"PASS":"FAIL"); }
    IDirect3DDevice9Ex*ex=0; bool isEx=SUCCEEDED(d->QueryInterface(IID_IDirect3DDevice9Ex,(void**)&ex)); if(ex)ex->Release(); printf("device is D3D9Ex: %d\n",isEx);
    /* managed resources: all mips, compressed, buffers, cube */
    IDirect3DTexture9*tex; CK(d->CreateTexture(64,64,0,0,D3DFMT_DXT5,D3DPOOL_MANAGED,&tex,0)); for(UINT i=0;i<tex->GetLevelCount();i++){D3DLOCKED_RECT l;CK(tex->LockRect(i,&l,0,0));memset(l.pBits,0x55,16);CK(tex->UnlockRect(i));}
    IDirect3DCubeTexture9*cu; CK(d->CreateCubeTexture(16,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&cu,0)); D3DLOCKED_RECT cl; CK(cu->LockRect((D3DCUBEMAP_FACES)3,0,&cl,0,0)); cu->UnlockRect((D3DCUBEMAP_FACES)3,0);
    IDirect3DVertexBuffer9*vb; CK(d->CreateVertexBuffer(1024,0,0,D3DPOOL_MANAGED,&vb,0)); void*p; CK(vb->Lock(0,0,&p,0)); memset(p,1,1024); vb->Unlock();
    IDirect3DIndexBuffer9*ib; CK(d->CreateIndexBuffer(1024,0,D3DFMT_INDEX16,D3DPOOL_MANAGED,&ib,0)); CK(ib->Lock(0,0,&p,0)); ib->Unlock(); puts("PASS managed resources");
    IDirect3DPixelShader9*fx,*fin,*shd,*fog; CK(d->CreatePixelShader(kFxaa,&fx)); CK(d->CreatePixelShader(kFinal,&fin)); CK(d->CreatePixelShader(kShadow,&shd)); CK(d->CreatePixelShader(kFog,&fog)); bool aa=has(argc,argv,"aa");
    IDirect3DSurface9*bb; CK(d->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,&bb));
    IDirect3DSurface9*scene,*ldrS,*stS; IDirect3DTexture9*sceneT,*ldr; CK(d->CreateRenderTarget(W,H,D3DFMT_A16B16G16R16F,D3DMULTISAMPLE_NONE,0,0,&scene,0));
    CK(d->CreateTexture(W,H,1,D3DUSAGE_RENDERTARGET,D3DFMT_A16B16G16R16F,D3DPOOL_DEFAULT,&sceneT,0)); CK(d->CreateTexture(W,H,1,D3DUSAGE_RENDERTARGET,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&ldr,0)); ldr->GetSurfaceLevel(0,&ldrS); sceneT->GetSurfaceLevel(0,&stS);
    int frames=argc>1?atoi(argv[1]):40; unsigned first=0,last=0; DWORD t0=GetTickCount(); static double gap[5000]; LARGE_INTEGER hz,was={},is; QueryPerformanceFrequency(&hz);
    for(int f=0;f<frames;f++){
        /* like the real frame: reflection first (tilted z), camera-relative matrices with c5 = -position, scene drawn straight into a texture */
        float vp[16]={},rf[16]={0.117708f,0.270904f,0,0.973315f,0.830803f,-0.0383815f,0,-0.137899f,0,-1.46643f,0.681166f,0.183417f,0,0,-2128.81f,0.000976562f};
        float c4[4]={0,0,0,1},c5[4]={-1000.f-f,-2000,-100,1},bad[4]={9,9,9,9}; camera(vp,0,0,0,0.3+f*0.002,(double)W/H); CK(d->BeginScene());
        float quad[4][10]; for(int i=0;i<4;i++){float x=(i&1)*(float)W-.5f,y=(i>>1)*(float)H-.5f; float v[10]={x,y,0,1,(float)(i&1),(float)(i>>1),0,1,1,1}; memcpy(quad[i],v,40);}
        CK(d->SetFVF(D3DFVF_XYZRHW|D3DFVF_TEX2|D3DFVF_TEXCOORDSIZE4(1)));
        CK(d->SetRenderTarget(0,ldrS)); CK(d->SetVertexShaderConstantF(0,rf,4)); CK(d->SetVertexShaderConstantF(4,c4,1)); CK(d->SetVertexShaderConstantF(5,bad,1));
        CK(d->SetRenderTarget(0,stS)); CK(d->SetVertexShaderConstantF(0,vp,4)); CK(d->SetVertexShaderConstantF(4,c4,1)); CK(d->SetVertexShaderConstantF(5,c5,1)); CK(d->Clear(0,0,D3DCLEAR_TARGET,0x80408020,1,0));
        CK(d->SetRenderTarget(0,ldrS)); CK(d->SetTexture(0,sceneT)); CK(d->SetPixelShader(shd)); CK(d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,quad,40)); CK(d->SetPixelShader(fog)); CK(d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,quad,40));
        CK(d->SetPixelShader(0)); CK(d->SetRenderTarget(0,aa?ldrS:bb)); CK(d->SetTexture(0,sceneT)); CK(d->SetPixelShader(fin)); CK(d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,quad,40)); CK(d->SetPixelShader(0)); CK(d->Clear(0,0,D3DCLEAR_TARGET,0xFF3366CC,1,0));
        if(aa){
        CK(d->SetRenderTarget(0,bb)); CK(d->Clear(0,0,D3DCLEAR_TARGET,0xFF000000,1,0)); CK(d->SetTexture(0,ldr)); CK(d->SetPixelShader(fx)); CK(d->SetFVF(D3DFVF_XYZRHW|D3DFVF_TEX2|D3DFVF_TEXCOORDSIZE4(1)));
        float c0[4]={-.5f/W,-.5f/H,.5f/W,.5f/H},c6[4]={-2.f/W,-2.f/H,2.f/W,2.f/H},c7[4]={8.f/W,8.f/H,-4.f/W,-4.f/H},c8[4]={.299f,.587f,.114f,0}; CK(d->SetPixelShaderConstantF(6,c0,1));CK(d->SetPixelShaderConstantF(7,c6,1));CK(d->SetPixelShaderConstantF(8,c7,1));CK(d->SetPixelShaderConstantF(0,c8,1));
        float q[4][10]; for(int i=0;i<4;i++){float x=(i&1)*(float)W-.5f,y=(i>>1)*(float)H-.5f; float v[10]={x,y,0,1,(float)(i&1),(float)(i>>1),0,0,1,1}; memcpy(q[i],v,40);} CK(d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,q,40)); }
        CK(d->SetPixelShader(0)); RECT hud={(LONG)W-20,(LONG)H-20,(LONG)W,(LONG)H}; CK(d->ColorFill(bb,&hud,0xFF00FF00)); CK(d->EndScene());
        if(f==0)first=readPx(d,W/2,H/2); if(f==frames-1){last=readPx(d,W/2,H/2); unsigned h=readPx(d,W-5,H-5); printf("%s HUD pixel %06X\n",h==0x00FF00?"PASS":"FAIL",h);}
        CK(d->Present(0,0,0,0)); QueryPerformanceCounter(&is); if(f<5000)gap[f]=(is.QuadPart-was.QuadPart)*1000.0/hz.QuadPart; was=is; if(frames>100&&!fps)Sleep(10); if(full&&!excl&&f==5){SetWindowPos(w,HWND_TOPMOST,37,21,300,200,0);} if(full&&!excl&&f<120)pump(10); MSG m; while(PeekMessage(&m,0,0,0,PM_REMOVE))DispatchMessage(&m);
    }
    printf("%s scene pixel first %06X last %06X (want 3366CC)\n",(first==0x3366CC&&last==0x3366CC)?"PASS":"FAIL",first,last); printf("%d frames %lu ms\n",frames,GetTickCount()-t0);
    if(fps){ int n=frames-20; double *g=gap+20,want=1000.0/(fps>0?fps:1),sum=0; for(int i=0;i<n;i++)sum+=g[i]; for(int i=1;i<n;i++)for(int k=i;k&&g[k]<g[k-1];k--){double t=g[k];g[k]=g[k-1];g[k-1]=t;}
        printf("frame gaps ms: 5%% %.2f, median %.2f, 95%% %.2f, average %.2f\n",g[n/20],g[n/2],g[n*19/20],sum/n);
        if(fps>0) printf("%s limiter median %.2f ms (want %.2f)\n",g[n/2]>want*.99&&g[n/2]<want*1.01?"PASS":"FAIL",g[n/2],want); }
    if(full&&!excl){ RECT q; GetWindowRect(w,&q); bool ok=q.left==0&&q.top==0&&q.right==(LONG)W&&q.bottom==(LONG)H&&!(GetWindowLong(w,GWL_EXSTYLE)&WS_EX_TOPMOST); printf("%s displaced window restored: %ld,%ld,%ld,%ld\n",ok?"PASS":"FAIL",q.left,q.top,q.right,q.bottom); }
    if(full&&!excl){ ShowWindow(w,SW_MINIMIZE); printf("%s forced minimise refused\n",!IsIconic(w)?"PASS":"FAIL"); SendMessageW(w,WM_SYSCOMMAND,SC_MINIMIZE,0); printf("%s requested minimise allowed\n",IsIconic(w)?"PASS":"FAIL"); ShowWindow(w,SW_RESTORE); }
    bb->Release(); if(!full){pp.BackBufferWidth=0; pp.BackBufferHeight=0;} scene->Release();ldrS->Release();stS->Release();sceneT->Release();ldr->Release(); CK(d->Reset(&pp)); puts("PASS reset"); if(full){ printf("%s mode after reset windowed %d\n",windowed(d)==!excl?"PASS":"FAIL",windowed(d)); pp.Windowed=TRUE; CK(d->Reset(&pp)); pp.Windowed=FALSE; CK(d->Reset(&pp)); printf("%s fullscreen > window > fullscreen, windowed %d\n",windowed(d)==!excl?"PASS":"FAIL",windowed(d)); } return 0; }
