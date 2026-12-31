/* usage: game.exe <frames> [full] [small] [excl] [fps=N]
 * Fake game: same D3D9 pattern as Dishonored (existing IDirect3D9, pure device, managed textures, HUD). */
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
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
    /* textures.dat with one 256x128 DXT1 entry: data full of 'A' patterns becomes 'B' */
    static BYTE before[16384],after[16384]; for(int i=0;i<16384;i++){before[i]=(BYTE)(i*7+i/251);after[i]=(BYTE)(i*3+1);} bool tx=has(argc,argv,"tex");
    if(tx){ struct{char m[8];DWORD n,es;ULONGLONG hash;DWORD w,h,f,s;ULONGLONG at;}q={"DMTEX01",1,32,texture_hash(before,16384),256,128,D3DFMT_DXT1,16384,48}; FILE*o=fopen("textures.dat","wb"); fwrite(&q,1,sizeof q,o); fwrite(after,1,16384,o); fclose(o); }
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
    if(tx) for(int c=0;c<3;c++){ /* a known texture, an unknown one, and the known one with its levels locked together */
        IDirect3DTexture9*t; CK(d->CreateTexture(256,128,0,0,D3DFMT_DXT1,D3DPOOL_MANAGED,&t,0)); D3DLOCKED_RECT l,m; CK(t->LockRect(0,&l,0,0)); if(c==2)CK(t->LockRect(1,&m,0,0)); memcpy(l.pBits,before,16384); if(c==1)((BYTE*)l.pBits)[0]^=1; if(c==2){memset(m.pBits,9,4096);CK(t->UnlockRect(1));} CK(t->UnlockRect(0));
        CK(t->LockRect(0,&l,0,D3DLOCK_READONLY)); bool same=!memcmp(l.pBits,after,16384),kept=!memcmp((BYTE*)l.pBits+1,before+1,16383); t->UnlockRect(0); printf("%s texture case %d: %s\n",(c==1?kept:same)?"PASS":"FAIL",c,same?"replaced":kept?"original kept":"damaged"); t->Release(); }
    IDirect3DSurface9*bb; CK(d->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,&bb));
    int frames=argc>1?atoi(argv[1]):40; unsigned first=0,last=0; DWORD t0=GetTickCount(); static double gap[5000]; LARGE_INTEGER hz,was={},is; QueryPerformanceFrequency(&hz);
    for(int f=0;f<frames;f++){
        CK(d->BeginScene()); CK(d->SetRenderTarget(0,bb)); CK(d->Clear(0,0,D3DCLEAR_TARGET,0xFF3366CC,1,0));
        RECT hud={(LONG)W-20,(LONG)H-20,(LONG)W,(LONG)H}; CK(d->ColorFill(bb,&hud,0xFF00FF00)); CK(d->EndScene());
        if(f==0)first=readPx(d,W/2,H/2); if(f==frames-1){last=readPx(d,W/2,H/2); unsigned h=readPx(d,W-5,H-5); printf("%s HUD pixel %06X\n",h==0x00FF00?"PASS":"FAIL",h);}
        CK(d->Present(0,0,0,0)); QueryPerformanceCounter(&is); if(f<5000)gap[f]=(is.QuadPart-was.QuadPart)*1000.0/hz.QuadPart; was=is; if(frames>100&&!fps)Sleep(10); if(full&&!excl&&f==5){SetWindowPos(w,HWND_TOPMOST,37,21,300,200,0);} if(full&&!excl&&f<120)pump(10); MSG m; while(PeekMessage(&m,0,0,0,PM_REMOVE))DispatchMessage(&m);
    }
    printf("%s scene pixel first %06X last %06X (want 3366CC)\n",(first==0x3366CC&&last==0x3366CC)?"PASS":"FAIL",first,last); printf("%d frames %lu ms\n",frames,GetTickCount()-t0);
    if(fps){ int n=frames-20; double *g=gap+20,want=1000.0/(fps>0?fps:1),sum=0; for(int i=0;i<n;i++)sum+=g[i]; for(int i=1;i<n;i++)for(int k=i;k&&g[k]<g[k-1];k--){double t=g[k];g[k]=g[k-1];g[k-1]=t;}
        printf("frame gaps ms: 5%% %.2f, median %.2f, 95%% %.2f, average %.2f\n",g[n/20],g[n/2],g[n*19/20],sum/n);
        if(fps>0) printf("%s limiter median %.2f ms (want %.2f)\n",g[n/2]>want*.99&&g[n/2]<want*1.01?"PASS":"FAIL",g[n/2],want); }
    if(full&&!excl){ RECT q; GetWindowRect(w,&q); bool ok=q.left==0&&q.top==0&&q.right==(LONG)W&&q.bottom==(LONG)H&&!(GetWindowLong(w,GWL_EXSTYLE)&WS_EX_TOPMOST); printf("%s displaced window restored: %ld,%ld,%ld,%ld\n",ok?"PASS":"FAIL",q.left,q.top,q.right,q.bottom); }
    if(full&&!excl){ ShowWindow(w,SW_MINIMIZE); printf("%s forced minimise refused\n",!IsIconic(w)?"PASS":"FAIL"); SendMessageW(w,WM_SYSCOMMAND,SC_MINIMIZE,0); printf("%s requested minimise allowed\n",IsIconic(w)?"PASS":"FAIL"); ShowWindow(w,SW_RESTORE); }
    bb->Release(); if(!full){pp.BackBufferWidth=0; pp.BackBufferHeight=0;} CK(d->Reset(&pp)); puts("PASS reset"); if(full){ printf("%s mode after reset windowed %d\n",windowed(d)==!excl?"PASS":"FAIL",windowed(d)); pp.Windowed=TRUE; CK(d->Reset(&pp)); pp.Windowed=FALSE; CK(d->Reset(&pp)); printf("%s fullscreen > window > fullscreen, windowed %d\n",windowed(d)==!excl?"PASS":"FAIL",windowed(d)); } return 0; }
