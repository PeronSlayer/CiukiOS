/* SPDX-License-Identifier: MIT
 * Reuse the production Properties harness and worker callbacks. */
#define main properties_regression_main
#include "files_properties_test.c"
#undef main
#include "../../../apps/desktop/tz_env.h"
#include "../../../sdk/sysroot-overlay/include/ciuki/intl.h"
static const char *test_fs;
static unsigned access_case;
static int test_info(const char *path,struct ciuki_file_info *out)
{
    int e=info(path,out);
    if (!e && access_case==1) out->mask&=~CIUKI_FILE_INFO_ACCESSED;
    if (!e && access_case==2) out->accessed=0;
    if (!e && access_case==3) out->accessed+=12*3600+34*60+56;
    return e;
}
static int test_filesystem(unsigned drive,char out[16])
{
    assert(!pthread_equal(main_thread,pthread_self()));
    assert(drive==2 || drive==3);
    if (!test_fs) return -EIO;
    snprintf(out,16,"%s",test_fs);return 0;
}
int main(void)
{
    main_thread=pthread_self();fake_reset();fake_image_tree();
    fake_file("/Documents/Access.txt",10,1);
    fake_create("/mnt/d",FM_DIR);fake_file("/mnt/d/Access.txt",10,1);
    fake_create(FM_DOS_ROOT,FM_DIR);fake_file(FM_DOS_ROOT "/Access.txt",10,1);
    du_init(&ui,pixels,760,520);assert(!files_setup(&app,&ui,&fake_vfs,"/Documents"));
    app.file_info=test_info;app.media_filesystem=test_filesystem;
    setenv("TZ","CET-1CEST,M3.5.0,M10.5.0/3",1);tzset();
    for (unsigned it=0;it<2;it++) {
        assert(!ciuki_intl_set_language(it ? "it" : "en"));
        static const char *const families[]={"FAT","FAT12","FAT16","FAT32","NTFS","exFAT",NULL};
        for (unsigned f=0;f<7;f++) for (unsigned drive=0;drive<2;drive++) {
            test_fs=families[f];
            sheet(drive ? "/mnt/d/Access.txt" : "/Documents/Access.txt");
            time_t stamp=1791676800;struct tm local;assert(desk_localtime(&stamp,&local));
            char expected[64];assert(strftime(expected,sizeof(expected),f<4 ? "%x" : "%x %X",&local));
            assert(!strcmp(app.property_general[10],expected));
            char line[96];snprintf(line,sizeof(line),"%s\t%s",it ? "Ultimo accesso:" : "Accessed:",expected);
            assert(strstr(app.property_text,line));
            assert(strchr(app.property_general[8],':') && strchr(app.property_general[9],':'));
            printf("PASS %s %s %s Accessed: %s\n",it ? "Italian" : "English",drive ? "D:" : "C:",test_fs ? test_fs : "unknown",expected);
            cancel();
        }
        /* The private DOS metadata contract has a FAT date field. */
        test_fs=NULL;sheet(FM_DOS_ROOT "/Access.txt");
        assert(app.property_general[10][0] && !strchr(app.property_general[10],':'));
        cancel();
        test_fs="FAT32";
        for (access_case=1;access_case<=3;access_case++) {
            sheet("/Documents/Access.txt");
            if (access_case==1) assert(!strcmp(app.property_general[10],"-"));
            else if (access_case==2) assert(!app.property_general[10][0]);
            else assert(app.property_general[10][0] && !strchr(app.property_general[10],':'));
            cancel();
        }
        access_case=0;
    }
    assert(!ciuki_intl_set_language("en"));files_destroy(&app);du_dialog_close(&ui);fake_assert_clean();
    return 0;
}
