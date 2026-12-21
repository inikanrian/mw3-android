s=open('gfx/d3d9/d3d9_bridge.cpp').read()
s=s.replace(
"case 4:*argumentCount=1;return d3d->GetAdapterCount();",
"case 4:{*argumentCount=1;auto c=d3d->GetAdapterCount();NFS_RUNTIME_LOG(ANDROID_LOG_INFO,\"D3D9\",\"GetAdapterCount=%u\",c);return c?c:1;}")
s=s.replace(
"case 5:*argumentCount=4;return d3d->GetAdapterIdentifier(args[1],args[2],static_cast<D3DADAPTER_IDENTIFIER9*>(pointer(args[3])));",
"""case 5:{*argumentCount=4;auto id=static_cast<D3DADAPTER_IDENTIFIER9*>(pointer(args[3]));HRESULT hr=d3d->GetAdapterIdentifier(args[1],args[2],id);NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"D3D9","GetAdapterIdentifier ad=%u flags=%u hr=%08x vendor=%04x dev=%04x",args[1],args[2],uint32_t(hr),id?id->VendorId:0,id?id->DeviceId:0);if(FAILED(hr)&&id){memset(id,0,sizeof(*id));strcpy(id->Driver,"nv4_disp.dll");strcpy(id->Description,"NVIDIA GeForce GTX 550 Ti");strcpy(id->DeviceName,"\\\\\\\\.\\\\DISPLAY1");id->DriverVersion.QuadPart=0x0006000E000A0000LL;id->VendorId=0x10DE;id->DeviceId=0x1244;id->SubSysId=0x124410DE;id->Revision=0xA1;return S_OK;}return hr;}""")
s=s.replace(
"case 6:*argumentCount=3;return d3d->GetAdapterModeCount(args[1],static_cast<D3DFORMAT>(args[2]));",
"case 6:{*argumentCount=3;auto c=d3d->GetAdapterModeCount(args[1],static_cast<D3DFORMAT>(args[2]));return c?c:1;}")
s=s.replace(
"case 7:*argumentCount=5;return d3d->EnumAdapterModes(args[1],static_cast<D3DFORMAT>(args[2]),args[3],static_cast<D3DDISPLAYMODE*>(pointer(args[4])));",
"""case 7:{*argumentCount=5;auto m=static_cast<D3DDISPLAYMODE*>(pointer(args[4]));HRESULT hr=d3d->EnumAdapterModes(args[1],static_cast<D3DFORMAT>(args[2]),args[3],m);if(FAILED(hr)&&m){m->Width=960;m->Height=540;m->RefreshRate=60;m->Format=D3DFMT_X8R8G8B8;return S_OK;}return hr;}""")
s=s.replace(
"case 8:*argumentCount=3;return d3d->GetAdapterDisplayMode(args[1],static_cast<D3DDISPLAYMODE*>(pointer(args[2])));",
"""case 8:{*argumentCount=3;auto m=static_cast<D3DDISPLAYMODE*>(pointer(args[2]));HRESULT hr=d3d->GetAdapterDisplayMode(args[1],m);if(FAILED(hr)&&m){m->Width=960;m->Height=540;m->RefreshRate=60;m->Format=D3DFMT_X8R8G8B8;return S_OK;}return hr;}""")
open('gfx/d3d9/d3d9_bridge.cpp','w').write(s)
print('ok')
