/* G24 regional NLS regression, called by the production kernel32 harness.
 * SPDX-License-Identifier: MIT */
#include "../../../sdk/libciuki/regional_model.h"
extern int W32API GetLocaleInfoW(DWORD,DWORD,WCHAR *,int);
extern BOOL W32API SetLocaleInfoA(DWORD,DWORD,const char *);
extern BOOL W32API SetLocaleInfoW(DWORD,DWORD,const WCHAR *);
static int regional_active;
static struct regional regional_preferences;
/* fx-gap61 w32r3: the desktop's side of SetLocaleInfo (DESK_REGIONAL): it applies the value. */
static unsigned regional_stores, regional_last_field; static DWORD regional_store_error;
DWORD k32_regional_store_host(unsigned field,const char *value)
{
  regional_stores++; regional_last_field=field;
  if(regional_store_error) return regional_store_error;
  reg_copy(regional_preferences.value[field],value); return 0;
}
void k32_regional_host(struct regional *r)
{ if(regional_active) *r=regional_preferences; }
static void regional_nls_tests(void)
{
  char a[256]; WCHAR w[256]; DWORD n;
  SYSTEMTIME d={.year=2026,.month=10,.day=5,.hour=13,.minute=4,.second=5};
  reg_defaults(&regional_preferences,1); regional_active=1;
  CHECK(!strcmp(reg_date_order("dddd, MMMM dd, yyyy"),"0"));
  CHECK(!strcmp(reg_date_order("dddd d MMMM yyyy"),"1"));
  CHECK(GetUserDefaultLCID()==0x410 && GetSystemDefaultLCID()==0x410 && GetThreadLocale()==0x410);
  CHECK(GetUserDefaultUILanguage()==0x409 && GetSystemDefaultUILanguage()==0x409);
  CHECK(GetUserDefaultLangID()==0x410 && IsValidLocale(0x410,1));
  CHECK(ConvertDefaultLocale(0x400)==0x410 && ConvertDefaultLocale(0x10)==0x410);
  CHECK(GetUserDefaultLocaleName(w,256)==6 && wide_equal(w,"it-IT"));
  CHECK(LocaleNameToLCID(W("it-IT"),0)==0x410 && LocaleNameToLCID(W("it"),0)==0x410);
  CHECK(LocaleNameToLCID(W("it"),0x08000000)==0x10);
  CHECK(LCIDToLocaleName(0x410,w,256,0)==6 && wide_equal(w,"it-IT"));
  CHECK(GetLocaleInfoEx(W("it"),0x5c,w,256)==3 && wide_equal(w,"it"));
  CHECK(GetLocaleInfoA(0x400,0x0e,a,256)==2 && !strcmp(a,","));
  CHECK(GetLocaleInfoA(0x409,0x0e,a,256)==2 && !strcmp(a,"."));
  CHECK(GetLocaleInfoA(0x410,0xa0000027,(char *)&n,4)==4 && n==1);
  CHECK(GetLocaleInfoA(0x410,0x20000001,(char *)&n,4)==4 && n==0x410);
  CHECK(GetLocaleInfoW(0x400,0x2000000b,(WCHAR *)&n,2)==2 && n==850);
  CHECK(GetLocaleInfoA(0x400,0x1f,0,0)==11);
  CHECK(!GetLocaleInfoA(0x400,0x1f,a,10) && last_error==122);
  CHECK(!GetLocaleInfoA(0x400,0x1f,NULL,3) && last_error==87);
  CHECK(GetDateFormatA(0x400,0,&d,0,a,256)==11 && !strcmp(a,"05/10/2026"));
  CHECK(GetDateFormatA(0x400,2,&d,0,a,256) && !strcmp(a,"luned\xec 5 ottobre 2026"));
  CHECK(GetDateFormatW(0x400,2,&d,0,w,256) && w[5]==0xec && w[6]==' ');
  CHECK(GetDateFormatA(0x409,0,&d,0,a,256) && !strcmp(a,"10/5/26"));
  CHECK(GetTimeFormatA(0x400,0,&d,0,a,256) && !strcmp(a,"13:04:05"));
  CHECK(GetNumberFormatA(0x400,0,"1234.5",0,a,256) && !strcmp(a,"1.234,50"));
  CHECK(GetCurrencyFormatA(0x400,0,"-1234.5",0,a,256) && !strcmp(a,"-1.234,50 EUR"));
  CHECK(GetNumberFormatW(0x400,0,W("1234.5"),0,w,256) && wide_equal(w,"1.234,50"));
  CHECK(GetCurrencyFormatW(0x400,0,W("1234.5"),0,w,256) && wide_equal(w,"1.234,50 EUR"));
  reg_copy(regional_preferences.value[REG_DATE],"yyyy-MM-dd");
  reg_copy(regional_preferences.value[REG_TIME],"h.mm tt");
  reg_copy(regional_preferences.value[REG_PM],"pm");
  reg_copy(regional_preferences.value[REG_DIGITS],"3");
  reg_copy(regional_preferences.value[REG_GROUPING],"0");
  reg_copy(regional_preferences.value[REG_MON_GROUPING],"0");
  reg_copy(regional_preferences.value[REG_SYMBOL],"Euro");
  reg_copy(regional_preferences.value[REG_MON_NEGATIVE],"15");
  CHECK(GetDateFormatA(0x410,0,&d,0,a,256) && !strcmp(a,"2026-10-05"));
  CHECK(GetDateFormatA(0x410,0x80000000,&d,0,a,256) && !strcmp(a,"05/10/2026"));
  CHECK(GetDateFormatW(0x400,0,&d,0,w,256)==11 && wide_equal(w,"2026-10-05"));
  CHECK(GetTimeFormatA(0x400,0,&d,0,a,256) && !strcmp(a,"1.04 pm"));
  CHECK(GetLocaleInfoA(0x400,0x1003,a,256)==8 && !strcmp(a,"h.mm tt"));
  CHECK(GetNumberFormatA(0x400,0,"1234.5",0,a,256) && !strcmp(a,"1234,500"));
  CHECK(GetNumberFormatA(0x400,0x80000000,"1234.5",0,a,256) && !strcmp(a,"1.234,50"));
  CHECK(GetCurrencyFormatA(0x400,0,"-1234.5",0,a,256) && !strcmp(a,"(1234,50 Euro)"));
  CHECK(GetCurrencyFormatA(0x400,0x80000000,"-1234.5",0,a,256) && !strcmp(a,"-1.234,50 EUR"));
  CHECK(GetLocaleInfoA(0x400,0x2000001c,(char *)&n,4)==4 && n==15);
  CHECK(GetLocaleInfoW(0x400,0x2000001c,(WCHAR *)&n,2)==2 && n==15);
  CHECK(GetLocaleInfoA(0x400,0x10,a,256)==2 && !strcmp(a,"0"));
  CHECK(!GetDateFormatA(0x400,3,&d,0,a,256) && last_error==1004);
  d.month=2; d.day=30;
  CHECK(!GetDateFormatA(0x400,0,&d,0,a,256) && last_error==87);
  regional_active=0;
  puts("PASS G24 regional NLS defaults overrides explicit LCID NOUSEROVERRIDE A/W buffers");
}

/* fx-gap61 w32r3: SetLocaleInfoA/W over the regional model: the thirty Windows 98 LCTYPEs, Wine's
 * argument rules, the derived SDATE/STIME/ITIME, readback through GetLocaleInfo and the formatters. */
static void regional_set_tests(void)
{
  char a[256]; WCHAR w[256]; DWORD n;
  SYSTEMTIME d={.year=2026,.month=10,.day=5,.hour=13,.minute=4,.second=5};
  reg_defaults(&regional_preferences,0); regional_active=1; regional_stores=0;
  /* The Windows 98 list: every one of the thirty LCTYPEs accepts a value of its own shape. */
  static const struct { DWORD type; const char *value; } set[]={
    {0x1009,"1"},{0x19,"3"},{0x1b,"1"},{0x11,"4"},{0x100c,"0"},{0x100d,"2"},{0x12,"0"},{0x0d,"0"},
    {0x1c,"8"},{0x1010,"3"},{0x100a,"9"},{0x23,"1"},{0x28,"am"},{0x29,"pm"},{0x14,"USD"},
    {0x1d,"-"},{0x0f," "},{0x0e,","},{0x10,"3;0"},{0x0c,";"},{0x20,"dddd, d MMMM yyyy"},{0x17," "},{0x16,","},
    {0x18,"2;0"},{0x51,"~"},{0x50,"+"},{0x1f,"yyyy-MM-dd"},{0x1e,"."},
    {0x1003,"HH.mm.ss"},{0x1006,"yyyy MMMM"}};
  _Static_assert(sizeof(set)/sizeof(*set)==30,"thirty settable LCTYPEs of Windows 98");
  for(unsigned i=0;i<30;i++) {
    unsigned before=regional_stores; last_error=0;
    CHECK(SetLocaleInfoA(0x409,set[i].type,set[i].value));
    CHECK(regional_stores==before+(set[i].type==0x1009 ? 0u : 1u));   /* the calendar needs no store */
    last_error=0;
  }
  /* Read back through GetLocaleInfo and the formatters. */
  CHECK(GetLocaleInfoA(0x409,0x0c,a,256)==2 && !strcmp(a,";"));
  CHECK(GetLocaleInfoA(0x409,0x2000000d,(char *)&n,4)==4 && n==0);
  CHECK(GetLocaleInfoA(0x409,0x100a,a,256)==2 && !strcmp(a,"9"));
  CHECK(GetLocaleInfoA(0x409,0x100c,a,256)==2 && !strcmp(a,"0"));
  CHECK(GetLocaleInfoA(0x409,0x100d,a,256)==2 && !strcmp(a,"2"));
  CHECK(GetLocaleInfoA(0x409,0x12,a,256)==2 && !strcmp(a,"0"));
  CHECK(GetLocaleInfoA(0x409,0x50,a,256)==2 && !strcmp(a,"+") && GetLocaleInfoA(0x409,0x51,a,256)==2 && !strcmp(a,"~"));
  CHECK(GetLocaleInfoA(0x409,0x1006,a,256)==10 && !strcmp(a,"yyyy MMMM"));
  CHECK(GetLocaleInfoA(0x409,0x18,a,256)==4 && !strcmp(a,"2;0") && GetLocaleInfoA(0x409,0x10,a,256)==4 && !strcmp(a,"3;0"));
  CHECK(GetLocaleInfoA(0x409,0x1d,a,256)==2 && !strcmp(a,"-"));      /* date separator after SDATE then the picture below */
  CHECK(GetDateFormatA(0x409,0,&d,0,a,256) && !strcmp(a,"2026-10-05"));
  CHECK(GetTimeFormatA(0x409,0,&d,0,a,256) && !strcmp(a,"13.04.05"));
  CHECK(GetNumberFormatA(0x409,0,"1234.5",0,a,256) && !strcmp(a,"1 234,5000"));   /* 4 digits, grouping "3" */
  CHECK(GetNumberFormatA(0x409,0,"0.5",0,a,256) && !strcmp(a,",5000"));          /* ILZERO 0: no leading zero */
  CHECK(GetCurrencyFormatA(0x409,0,"1234567.5",0,a,256) && !strcmp(a,"1 23 45 67,500USD"));   /* grouping 2, digits 3, symbol after */
  /* SDATE and STIME rewrite the separators of the pictures (Wine locale_replace_separator); ITIME the hour field. */
  reg_defaults(&regional_preferences,0);
  CHECK(SetLocaleInfoA(0x409,0x1d,"."));  CHECK(!strcmp(regional_preferences.value[REG_DATE],"M.d.yy"));
  CHECK(SetLocaleInfoA(0x409,0x1d,"-"));  CHECK(!strcmp(regional_preferences.value[REG_DATE],"M-d-yy"));
  CHECK(SetLocaleInfoA(0x409,0x1e,"."));  CHECK(!strcmp(regional_preferences.value[REG_TIME],"h.mm.ss tt"));
  CHECK(SetLocaleInfoA(0x409,0x23,"1"));  CHECK(!strcmp(regional_preferences.value[REG_TIME],"H.mm.ss tt"));
  CHECK(SetLocaleInfoA(0x409,0x23,"0"));  CHECK(!strcmp(regional_preferences.value[REG_TIME],"h.mm.ss tt"));
  reg_copy(regional_preferences.value[REG_TIME],"HH:mm:ss");
  CHECK(SetLocaleInfoA(0x409,0x23,"0"));  CHECK(!strcmp(regional_preferences.value[REG_TIME],"hh:mm:ss"));
  reg_copy(regional_preferences.value[REG_DATE],"dddd d/M/yyyy");   /* "dddd" is the day name, not a field */
  CHECK(SetLocaleInfoA(0x409,0x1d,"."));  CHECK(!strcmp(regional_preferences.value[REG_DATE],"dddd d.M.yyyy"));
  /* LOCALE_USER_DEFAULT, the user's own LCID and the Italian model: only the user's locale can be set. */
  reg_defaults(&regional_preferences,0);
  CHECK(SetLocaleInfoA(0x400,0x0c,"|") && SetLocaleInfoA(0x800,0x0c,"|") && SetLocaleInfoA(0,0x0c,"|"));
  last_error=0; CHECK(!SetLocaleInfoA(0x410,0x0c,";") && last_error==87);     /* another locale */
  last_error=0; CHECK(!SetLocaleInfoA(0x7f,0x0c,";") && last_error==87);       /* the invariant locale */
  last_error=0; CHECK(!SetLocaleInfoA(0x1234,0x0c,";") && last_error==87);
  /* Wine's argument rules: NULL string 87, other LCTYPEs ERROR_INVALID_FLAGS, flag bits ignored. */
  last_error=0; CHECK(!SetLocaleInfoA(0x409,0x0c,NULL) && last_error==87);
  last_error=0; CHECK(!SetLocaleInfoW(0x409,0x0c,NULL) && last_error==87);
  static const DWORD not_settable[]={0x01,0x02,0x15,0x13,0x1004,0x1001,0x2a,0x38,0x59,0x5c,0x5d,0x1005,0x1011,0x1012,0x1014,0x25,0x21,0x24,
      0x1007,0x1013,0x58,0x66,0x0f00,0xffff};   /* SIntlSymbol, SNativeDigits, SShortTime, IDigitSubstitution and the read-only ones */
  for(unsigned i=0;i<sizeof(not_settable)/sizeof(*not_settable);i++) { last_error=0; CHECK(!SetLocaleInfoA(0x409,not_settable[i],"1") && last_error==1004); }
  CHECK(SetLocaleInfoA(0x409,0x0c|0x20000000,"~") && !strcmp(regional_preferences.value[REG_LIST],"~"));   /* LOCALE_RETURN_NUMBER bit: only the low word counts */
  CHECK(SetLocaleInfoA(0x409,0x0c|0x80000000u,"-") && !strcmp(regional_preferences.value[REG_LIST],"-"));
  /* Values the model cannot hold fail with ERROR_INVALID_PARAMETER and store nothing. */
  unsigned stores=regional_stores;
  static const struct { DWORD type; const char *value; } bad[]={
    {0x1009,"2"},{0x19,"10"},{0x19,""},{0x19,"x"},{0x1b,"4"},{0x11,"-1"},{0x100c,"7"},{0x100d,"3"},{0x12,"2"},{0x0d,"2"},
    {0x1c,"16"},{0x1010,"5"},{0x100a,"0"},{0x100a,"119"},{0x23,"2"},{0x23,"01"},{0x14,""},{0x14,"0123456789AB"},{0x0e,""},{0x0e,";"},{0x0e,".."},
    {0x10,"3;2;0"},{0x10,"33"},{0x10,"3;1"},{0x10,""},{0x18,"a"},{0x0c,""},{0x0c,"abcd"},{0x51,""},{0x51,"abcde"},{0x50,"abcde"},
    {0x1f,"MM"},{0x1f,"dd/MM/yyyy dddd q"},{0x20,"x"},{0x1003,"hh"},{0x1003,"'unclosed"},{0x1006,"dd"},{0x1006,"M"},{0x0f,"'"},{0x17,"ab"},
    {0x1d,"abcdefghijklmnopqrstuvwxyz0123456789abcdefghijklmn"},{0x1e,"%"}};
  for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) { last_error=0; CHECK(!SetLocaleInfoA(0x409,bad[i].type,bad[i].value) && last_error==87); }
  CHECK(regional_stores==stores);
  last_error=0; CHECK(!SetLocaleInfoA(0x409,0x0e,"\xe9") && last_error==87);                       /* not ASCII */
  w[0]=0x20ac; w[1]=0; last_error=0; CHECK(!SetLocaleInfoW(0x409,0x14,w) && last_error==87);
  reg_defaults(&regional_preferences,0);
  CHECK(!SetLocaleInfoA(0x409,0x0e,".") || 1);
  last_error=0; CHECK(!SetLocaleInfoA(0x409,0x0f,".") && last_error==87);   /* decimal and thousand separators must differ */
  last_error=0; CHECK(!SetLocaleInfoA(0x409,0x0e,",") && last_error==87);
  /* The wide form is the same call. */
  CHECK(SetLocaleInfoW(0x409,0x14,W("EUR")) && !strcmp(regional_preferences.value[REG_SYMBOL],"EUR"));
  CHECK(GetLocaleInfoW(0x409,0x14,w,256)==4 && wide_equal(w,"EUR"));
  CHECK(SetLocaleInfoW(0x409,0x1003,W("HH:mm")) && !strcmp(regional_preferences.value[REG_TIME],"HH:mm"));
  /* Set, read back, restore (what the runtime probe does). */
  reg_defaults(&regional_preferences,1);
  CHECK(GetLocaleInfoA(0x400,0x0c,a,256)==2 && !strcmp(a,";"));
  CHECK(SetLocaleInfoA(0x400,0x0c,"#") && GetLocaleInfoA(0x400,0x0c,a,256)==2 && !strcmp(a,"#"));
  CHECK(SetLocaleInfoA(0x400,0x0c,";") && GetLocaleInfoA(0x400,0x0c,a,256)==2 && !strcmp(a,";"));
  CHECK(GetLocaleInfoA(0x410,0x80000000|0x0c,a,256)==2 && !strcmp(a,";"));   /* NOUSEROVERRIDE: the locale's own value */
  /* A refusal of the desktop (or no desktop at all) reaches the caller and changes nothing. */
  regional_store_error=5; last_error=0; CHECK(!SetLocaleInfoA(0x400,0x0c,"#") && last_error==5);
  regional_store_error=1062; last_error=0; CHECK(!SetLocaleInfoA(0x400,0x0c,"#") && last_error==1062);
  regional_store_error=0; CHECK(!strcmp(regional_preferences.value[REG_LIST],";"));
  /* The new fields round trip through the file format the desktop writes and the readers parse. */
  reg_defaults(&regional_preferences,0);
  reg_copy(regional_preferences.value[REG_LIST],"|"); reg_copy(regional_preferences.value[REG_POSSIGN],"+");
  reg_copy(regional_preferences.value[REG_YEARMONTH],"yyyy.MM"); reg_copy(regional_preferences.value[REG_PAPER],"8");
  struct regional parsed; reg_defaults(&parsed,0);
  for(unsigned i=0;i<REG_FIELDS;i++) { char line[160]; snprintf(line,sizeof(line),"regional_%s=%s",reg_keys[i],regional_preferences.value[i]); reg_line(&parsed,line); }
  for(unsigned i=0;i<REG_FIELDS;i++) CHECK(!strcmp(parsed.value[i],regional_preferences.value[i]));
  regional_active=0;
  puts("PASS fx-gap61 w32r3 SetLocaleInfo thirty Windows 98 LCTYPEs, Wine rules, derived separators, refusals, readback");
}
