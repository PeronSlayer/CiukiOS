/* fx-dosfit: production viewport pixels, independent coverage oracle and
 * the same printable raster font as the virtual VGA BIOS.
 * Included by dosbox_properties_test.c; SPDX-License-Identifier: MIT */
static void fit_frame(const char *folder, const char *name, const uint32_t *pixels)
{
    if (!folder) return;
    char path[1024]; assert(snprintf(path,sizeof(path),"%s/%s.ppm",folder,name)<(int)sizeof(path));
    FILE *f=fopen(path,"wb"); assert(f);
    assert(fprintf(f,"P6\n640 452\n255\n")>0);
    for (unsigned y=28;y<480;y++) for (unsigned x=0;x<640;x++) {
        uint32_t p=pixels[y*640+x];
        assert(fputc((p>>16)&255,f)!=EOF && fputc((p>>8)&255,f)!=EOF && fputc(p&255,f)!=EOF);
    }
    assert(!fclose(f));
}
static void fit_text_geometry(const uint8_t glyphs[95*32],unsigned columns,unsigned rows)
{
    static uint32_t guest[640*480],pixels[640*480];
    memset(guest,0,sizeof(guest)); memset(pixels,0,sizeof(pixels));
    struct du_canvas canvas={pixels,640,480,{0,0,640,480}};
    struct dosbox_window w={0}; w.profile.toolbar=1; w.columns=columns; w.rows=rows;
    unsigned height=rows==50 ? 8 : 16, scale=columns==40 ? 2 : 1;
    const char *line="= . : ;  SET BLASTER=A220  INSTALL.EXE";
    for (unsigned row=0;row<rows;row++) for (unsigned col=0;line[col];col++)
        for (unsigned y=0;y<height;y++) {
            unsigned at=((unsigned char)line[col]-32)*32+y*(height==8 ? 4 : 2)+1;
            unsigned bits=glyphs[at];
            if (height==8) bits|=glyphs[at+2]; /* production VGA 8-row font */
            for (unsigned x=0;x<8;x++) if (bits&(128u>>x))
                for (unsigned dx=0;dx<scale;dx++)
                    guest[(40+row*height+y)*640+(col*8+x)*scale+dx]=0xAAAAAA;
        }
    db_paint_rows(&w,&canvas,guest,NULL,NULL);
    for (unsigned y=0;y<452;y++) for (unsigned x=0;x<640;x++)
        assert(pixels[(y+28)*640+x]==fit_reference(guest,x,y));
    unsigned ink_rows=0;
    for (unsigned row=0;row<rows;row++) for (unsigned col=0;line[col];col++) {
        if (!strchr("=.:;",line[col])) continue;
        for (unsigned sy=40+row*height;sy<40+(row+1)*height;sy++) {
            unsigned ink=0,seen=0;
            for (unsigned x=col*8*scale;x<(col+1)*8*scale;x++) if (guest[sy*640+x]) {
                ink++;
                for (unsigned dy=sy*452/480;dy*480<(sy+1)*452;dy++)
                    seen+=pixels[(dy+28)*640+x]!=0;
            }
            if (ink) { assert(seen); ink_rows++; }
        }
    }
    assert(ink_rows);
    printf("PASS fx-dosfit text %ux%u: = . : ; ink_rows=%u, full viewport oracle\n",columns,rows,ink_rows);
}
static void fit_tests(const char *folder)
{
    static uint32_t guest[640*480],pixels[640*480],nearest[640*480];
    struct du_canvas canvas={pixels,640,480,{0,0,640,480}};
    struct dosbox_window w={0}; w.profile.toolbar=1; w.columns=80; w.rows=25;
    uint8_t glyphs[95*32];
    FILE *font=fopen(DOSFIT_FONT,"rb"); assert(font && !fseek(font,64+95,SEEK_SET));
    assert(fread(glyphs,1,sizeof(glyphs),font)==sizeof(glyphs) && !fclose(font));
    const char *line="SET BLASTER=A220  INSTALL.EXE  C:\\>  = . : ;";
    for (unsigned row=0;row<25;row++) for (unsigned col=0;line[col];col++)
        for (unsigned y=0;y<16;y++) {
            unsigned bits=glyphs[((unsigned char)line[col]-32)*32+y*2+1];
            for (unsigned x=0;x<8;x++) if (bits&(128u>>x))
                guest[(40+row*16+y)*640+col*8+x]=0xAAAAAA;
        }
    for (unsigned zoom=0;zoom<3;zoom++) {
        w.profile.zoom=zoom;
        db_paint_rows(&w,&canvas,guest,NULL,NULL);
        for (unsigned y=28;y<480;y++) for (unsigned x=0;x<640;x++) {
            unsigned sx=(unsigned)db_source_x(&w,(int)x), sy=(unsigned)db_source_y(&w,(int)y);
            uint32_t expected=zoom ? guest[sy*640+sx] : fit_reference(guest,x,y-28);
            assert(pixels[y*640+x]==expected);
            nearest[y*640+x]=guest[sy*640+sx];
        }
        fit_frame(folder,zoom==0 ? "fit-text" : zoom==1 ? "100-text" : "125-text",pixels);
        if (zoom) continue;
        fit_frame(folder,"nearest-text",nearest);
        unsigned ink_rows=0,dropped_rows=0;
        /* Every source row containing punctuation ink contributes visible
         * ink in its own destination footprint, for all 25 cell positions. */
        for (unsigned row=0;row<25;row++) for (unsigned col=0;line[col];col++) {
            if (!strchr("=.:;",line[col])) continue;
            unsigned glyph_ink=0;
            for (unsigned sy=40+row*16;sy<40+(row+1)*16;sy++) {
                unsigned ink=0,seen=0,old_seen=0;
                for (unsigned x=col*8;x<(col+1)*8;x++) if (guest[sy*640+x]) {
                    ink++;
                    for (unsigned dy=sy*452/480;(dy*480)<((sy+1)*452);dy++) {
                        seen+=pixels[(dy+28)*640+x]!=0;
                        old_seen+=nearest[(dy+28)*640+x]!=0;
                    }
                }
                if (ink) { assert(seen); ink_rows++; glyph_ink++; dropped_rows+=!old_seen; }
            }
            assert(glyph_ink);
        }
        assert(dropped_rows); /* fixture actually catches the former defect */
        printf("PASS fx-dosfit text: = . : ; ink_rows=%u formerly_blank=%u, exact 100%%/125%%\n",ink_rows,dropped_rows);
    }
    w.profile.zoom=0;
    memset(guest,0,sizeof(guest)); memset(pixels,0,sizeof(pixels));
    /* Sweep a one-pixel horizontal graphics line through all 480 source
     * rows. Also erase its previous footprint through sparse damage. */
    for (unsigned sy=0;sy<480;sy++) {
        uint32_t source[15]={0},damage[15]={0};
        if (sy) { memset(guest+(sy-1)*640,0,640*4); source[(sy-1)/32]|=1u<<((sy-1)%32); }
        for (unsigned x=0;x<640;x++) guest[sy*640+x]=0xFFFFFF;
        source[sy/32]|=1u<<(sy%32);
        db_paint_rows(&w,&canvas,guest,source,damage);
        unsigned brightest=0;
        for (unsigned dy=0;dy<452;dy++) {
            uint32_t expected=fit_reference(guest,0,dy);
            assert(!!(damage[(dy+28)/32]&(1u<<((dy+28)%32)))==fit_dirty(source,dy));
            for (unsigned x=0;x<640;x++) assert(pixels[(dy+28)*640+x]==expected);
            if ((expected&255)>brightest) brightest=expected&255;
        }
        assert(brightest>=119); /* even a split white line retains >=47% intensity */
    }
    /* Horizontal/vertical RGB lines, boundaries and a three-row footprint. */
    for (unsigned y=0;y<480;y++) for (unsigned x=0;x<640;x++)
        guest[y*640+x]=(y%17==0 ? 0xFF0000u : 0)|(x%19==0 ? 0x00FF00u : 0)|(y%31==0 ? 0x0000FFu : 0);
    db_paint_rows(&w,&canvas,guest,NULL,NULL);
    for (unsigned y=28;y<480;y++) for (unsigned x=0;x<640;x++) assert(pixels[y*640+x]==fit_reference(guest,x,y-28));
    fit_frame(folder,"fit-graphics",pixels);
    uint32_t empty[15]={0},damage[15]={0};
    db_paint_rows(&w,&canvas,guest,empty,damage);
    for (unsigned i=0;i<15;i++) assert(!damage[i]);
    puts("PASS fx-dosfit graphics: all 480 single-pixel lines, RGB, edges, three-row coverage, sparse erase, idle damage");
    /* The text path applies the same filter but never damages unchanged
     * output, even when the source page/scanline was marked again. */
    w.text_diff=1;
    uint32_t all[15]; memset(all,255,sizeof(all)); memset(damage,0,sizeof(damage));
    db_paint_rows(&w,&canvas,guest,all,damage);
    for (unsigned i=0;i<15;i++) assert(!damage[i]);
    guest[120*640+83]^=0xffffff;
    db_paint_rows(&w,&canvas,guest,all,damage);
    unsigned changed_rows=0;
    for (unsigned y=28;y<480;y++) {
        changed_rows+=!!(damage[y/32]&(1u<<(y%32)));
        for (unsigned x=0;x<640;x++) assert(pixels[y*640+x]==fit_reference(guest,x,y-28));
    }
    assert(changed_rows && changed_rows<=2);
    memset(damage,0,sizeof(damage)); db_paint_rows(&w,&canvas,guest,all,damage);
    for (unsigned i=0;i<15;i++) assert(!damage[i]);
    puts("PASS fx-doswinlag text viewport: exact Fit pixels, single-pixel damage <=2 rows, repeated text damage=0");
    fit_text_geometry(glyphs,80,50);
    fit_text_geometry(glyphs,40,25);
}
