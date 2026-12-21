s=open('runtime/src/misc.c').read()
old='static void shim_SteamUser(void){ TM_INFO("SteamUser called"); RETC(steam_obj()); }'
new='''static void su_m0(void){ TM_INFO("SteamUser GetHSteamUser"); RET(1,1); }
static void su_m1(void){ TM_INFO("SteamUser BLoggedOn"); RET(1,1); }
static void su_m2(void){ TM_INFO("SteamUser GetSteamID"); RET64(0x0110000100000001ULL,1); }
static tm_shim_fn user_methods[]={su_m0,su_m1,su_m2,sm_m3,sm_country,sm_imgsize,sm_m6,sm_m7,sm_batt,sm_appid,sm_m10,sm_m11,sm_m12,sm_m13,sm_m14,sm_m15,sm_m16,sm_m17,sm_m18,sm_m19,sm_m20,sm_m21,sm_m22,sm_lang,sm_m24,sm_m25,sm_m26,sm_m27,sm_m28,sm_m29,sm_m30,sm_m31};
static tm_com_class c_user={"ISteamUser",32,user_methods,steam_names,0x53545553,0,0};
static void shim_SteamUser(void){ TM_INFO("SteamUser called"); static uint32_t o; if(!o)o=tm_com_new(&c_user,NULL); RETC(o); }'''
assert old in s
s=s.replace(old,new)
open('runtime/src/misc.c','w').write(s)
print('ok')
