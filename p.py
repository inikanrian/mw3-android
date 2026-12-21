import re
# nargs per method, ARG(0)=argumen stack pertama
T={
'Utils':[0,0,0,0,0,3,3,2,0,0,1,3,2,6,0,0,1,0,0,1,5,0,2,0],
'User':[0,0,1,7,2,4,2,0,0,3,9,6,0,3,4,2,1,3,0,4,2,3,2,0],
'Friends':[0,1,0,1,3,2,2,2,3,3,2,2,0,1,1,1,3,3,0,2,2,2,5,2,2,4,4,3,1,3,1,2,2,2,2,2,2,3,2,3,2,4,0,2,0,3,2,3,2,3,0,2,2,2,2,2,1],
'Apps':[0,0,0,0,0,0,1,1,1,0,0,5,1,1,1,2,1,3,3,1,1,1,3,0,0,1],
'Networking':[6,2,5,2,2,3,3,1,4,5,3,2,2,4,2,4,3,5,5,3,1,1],
'Matchmaking':[0,7,6,5,0,3,3,2,1,1,1,2,2,2,2,4,2,4,3,4,2,6,3,5,4,4,6,2,6,5,3,2,3,3,3,4,4],
'RemoteStorage':[3,3,3,3,4,1,1,1,2,1,4,2,2,1,1,1,1,1,0,2,2,0,0,1,3,4,6,6,0,1,11,2,3,3,3,3,3,3,2,3,2,1,2,1,2,3,2,3,2,5,11,3,2,6],
'UserStats':[0,2,2,2,2,4,2,1,1,3,0,1,2,3,2,4,4,4,5,1,3,1,2,2,2,2,5,6,6,4,0,0,4,5,2,1,2,2,3,3],
}
# return khusus: s=string b=buffer h=hidden steamid 6=handle64 z=0
R={('Utils',4):'s',('Utils',23):'s',('Utils',8):'100',('Utils',9):'24960',('Utils',17):'z',('Utils',19):'6',
('User',2):'h',('Friends',0):'s',('Friends',4):'h',('Friends',7):'s',('Friends',11):'s',('Friends',14):'s',('Friends',19):'h',('Friends',20):'s',('Friends',21):'s',('Friends',25):'h',('Friends',39):'h',('Friends',41):'h',('Friends',45):'s',('Friends',47):'s',('Friends',51):'h',
('Apps',4):'s',('Apps',5):'s',('Apps',20):'h',('Apps',21):'s',('Matchmaking',11):'h',('Matchmaking',17):'h',('Matchmaking',18):'s',('Matchmaking',23):'s',('Matchmaking',34):'h',
('RemoteStorage',9):'6',('RemoteStorage',29):'6',('RemoteStorage',31):'6',('UserStats',12):'s',('UserStats',22):'s'}
out=['/* fake Steam interfaces, generated */',
'static uint32_t sm_buf(void){ static uint32_t b; if(!b){ b=tm_galloc(1024); memset(G2H(b),0,1024);} return b; }',
'static uint32_t sm_str(void){ static uint32_t v; if(!v)v=tm_gstrdup("Player"); return v; }']
for name,ns in T.items():
 p=name.lower()
 for i,n in enumerate(ns):
  r=R.get((name,i),'1')
  if r=='s': body=f'RET(sm_str(),{n});'
  elif r=='h': body=f'if(ARG(0)){{wr32(ARG(0),1);wr32(ARG(0)+4,0x01100001);}} RET(ARG(0),{n});'
  elif r=='6': body=f'RET64(1,{n});'
  elif r=='z': body=f'RET(0,{n});'
  elif r.isdigit(): body=f'RET({r},{n});'
  else: body=f'RET(1,{n});'
  out.append(f'static void {p}_{i}(void){{ TM_INFO("Steam{name} m{i}"); {body} }}')
 out.append('static tm_shim_fn %s_methods[]={%s};'%(p,','.join(f'{p}_{i}' for i in range(len(ns)))))
 out.append('static const char *%s_names[]={%s};'%(p,','.join(f'"m{i}"' for i in range(len(ns)))))
 out.append(f'static tm_com_class c_{p}={{"ISteam{name}",{len(ns)},{p}_methods,{p}_names,0x53540000+{len(name)},0,0}};')
 out.append(f'static void shim_Steam{name}(void){{ TM_INFO("Steam{name} called"); static uint32_t o; if(!o)o=tm_com_new(&c_{p},NULL); RETC(o); }}')
# CreateInterface balikin Utils
out.append('static uint32_t steam_obj(void){ static uint32_t o; if(!o)o=tm_com_new(&c_utils,NULL); return o; }')
code='\n'.join(out)+'\n'
s=open('runtime/src/misc.c').read()
a=s.index('/* fake Steam interface object */')
b=s.index('static void shim_SteamUserStats')
b=s.index('\n',b)+1
s=s[:a]+code+s[b:]
open('runtime/src/misc.c','w').write(s)
print('ok',len(code))
