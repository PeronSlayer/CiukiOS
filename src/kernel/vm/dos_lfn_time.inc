/* Win9x long-file-name time conversion shared by the V86 IFS (dos_unified_lfn.inc)
 * and the Win16 host personality (dos_file_lfn.inc): packed DOS date/time <->
 * 64-bit FILETIME with the system time zone when one is linked, and the FindData
 * time-stamp triple. Register/record sources: docs/validation/fx-lfn.md.
 * SPDX-License-Identifier: GPL-2.0-only */
extern int32_t timezone_offset_at(int64_t) __attribute__((weak));
extern int64_t timezone_local_utc(int64_t) __attribute__((weak));

static __attribute__((unused)) bool lfn_leap(unsigned y) { return !(y%4) && (y%100 || !(y%400)); }
static __attribute__((unused)) unsigned lfn_month(unsigned y,unsigned m) {
    static const uint8_t days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    return days[m-1]+(m==2 && lfn_leap(y));
}
static __attribute__((unused)) int lfn_filetime(uint16_t date,uint16_t time,unsigned hundredths,uint64_t *out) {
    unsigned y=1980+(date>>9),m=(date>>5)&15,d=date&31;
    unsigned h=time>>11,min=(time>>5)&63,sec=(time&31)*2;
    if (!m || m>12 || !d || d>lfn_month(y,m) || h>23 || min>59 || sec>59 || hundredths>199) return -FS_EINVAL;
    int64_t days=0;
    for (unsigned i=1970;i<y;i++) days+=365+lfn_leap(i);
    for (unsigned i=1;i<m;i++) days+=lfn_month(y,i);
    int64_t seconds=(days+d-1)*86400+h*3600+min*60+sec+hundredths/100;
    if (timezone_local_utc) seconds=timezone_local_utc(seconds);
    *out=(uint64_t)(seconds+11644473600LL)*10000000u+(hundredths%100)*100000u; return 0;
}
static __attribute__((unused)) int lfn_dostime(uint64_t ft,uint16_t *date,uint16_t *time,unsigned *hundredths) {
    uint64_t whole=ft/10000000u;
    if (whole>16000000000ULL) return -FS_EINVAL;
    int64_t seconds=(int64_t)whole-11644473600LL;
    if (timezone_offset_at) seconds+=timezone_offset_at(seconds);
    if (seconds<315532800LL || seconds>=4354819200LL) return -FS_EINVAL;
    int64_t days=seconds/86400,rem=seconds%86400; unsigned y=1970,m=1;
    while (days>=365+lfn_leap(y)) { days-=365+lfn_leap(y); y++; }
    while (days>=lfn_month(y,m)) { days-=lfn_month(y,m); m++; }
    *date=(uint16_t)((y-1980)<<9|m<<5|(unsigned)(days+1));
    *time=(uint16_t)((unsigned)(rem/3600)<<11|(unsigned)(rem/60%60)<<5|(unsigned)(rem%60/2));
    *hundredths=(unsigned)(rem%2)*100+(unsigned)(ft%10000000u/100000u); return 0;
}
static __attribute__((unused)) void lfn_stamp(uint8_t *b,uint16_t date,uint16_t time,unsigned hundredths,bool dos) {
    uint64_t ft=0;
    if (dos) { fs_wr16(b,time); fs_wr16(b+2,date); return; }
    if (date) (void)lfn_filetime(date,time,hundredths,&ft);
    fs_wr32(b,(uint32_t)ft); fs_wr32(b+4,(uint32_t)(ft>>32));
}
static __attribute__((unused)) void lfn_times(uint8_t *b,const struct fat_entry *e,bool dos) {
    lfn_stamp(b,e->times.create_date,e->times.create_time,e->times.create_tenths,dos);
    lfn_stamp(b+8,e->times.access_date,0,0,dos);
    lfn_stamp(b+16,e->times.write_date,e->times.write_time,0,dos);
    if (!dos && e->provider_times) {
        const uint64_t ft[]={e->create_filetime,e->access_filetime,e->write_filetime};
        for (unsigned i=0;i<3;i++) if (ft[i]) { fs_wr32(b+8*i,(uint32_t)ft[i]); fs_wr32(b+8*i+4,(uint32_t)(ft[i]>>32)); }
    }
}
