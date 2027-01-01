/* Explicit on-demand check. Use the live immutable directory and private
 * scratch for JWA3 pages, so diagnosis never changes the selected cell. */
#define JAPAN_DIR "/sd/maps/japan/"
typedef struct {
    u32 ends[1000];
    u8 page[WALK_PAGE_BYTES];
    unsigned names, paths;
} sd_check_t;

static const char *check_geometry(sd_check_t *s)
{
    cz_stat_t st;
    if (!jp_load())
        return cz_stat(JAPAN_DIR "japan.idx",&st)==-CZ_ENOENT ? "missing" : "bad index";
    for (unsigned i=0;i<jp_cells;i++) {
        const u8 *r=jp_index+32*i;
        u32 shard=r32(r+4), off=r32(r+8), n=r32(r+12), bytes=r32(r+16);
        u32 comp=r32(r+24);
        if ((i && r32(r)<=r32(r-32)) || shard>=64 || off>0x50000000u ||
            !n || n>65535 || !bytes || bytes>(jp_zip?16u*1024*1024:MAP_CELL_BYTES) || bytes%4096 ||
            (jp_zip ? (!comp || comp>20u*1024*1024) : off%4096)) return "bad row";
        u32 end=off+(jp_zip ? 39+comp : ((38*n+4095)&~4095u)+bytes);
        if (s->ends[shard]<end) s->ends[shard]=end;
        if (!(i%4096)) cz_yield();
    }
    for (unsigned i=0;i<64;i++) if (s->ends[i]) {
        char path[64];
        snprintf(path,sizeof path,JAPAN_DIR "g%03u.%s",i,jp_zip?"zip":"bin");
        int rc=cz_stat(path,&st);
        if (rc==-CZ_ENOENT) return "missing file";
        if (rc<0 || st.size<s->ends[i]) return "bad file";
    }
    return jp_zip && !jp_edges ? "no edge hint" : "OK";
}

static const char *check_navigation(sd_check_t *s)
{
    if (!walk_directory()) {
        cz_stat_t st;
        return cz_stat(JAPAN_DIR "walk3.idx",&st)==-CZ_ENOENT &&
               cz_stat(JAPAN_DIR "walk2.idx",&st)==-CZ_ENOENT &&
               cz_stat(JAPAN_DIR "walk.idx",&st)==-CZ_ENOENT ? "missing" : "bad index";
    }
    cz_file_t *f=NULL;
    const char *error="bad index";
    if (walk_paged && cz_open(JAPAN_DIR "walk3.idx",CZ_O_RDONLY,&f)<0) return "unreadable";
    if (f && cz_seek(f,walk_body(),CZ_SEEK_SET)!=walk_body()) goto done;
    for (unsigned page=0;page<walk_pages;page++) {
        unsigned base=page*WALK_PAGE_ROWS;
        unsigned n=CZ_MIN((unsigned)WALK_PAGE_ROWS,walk_rows-base);
        const u8 *rows=f ? s->page : walk_index+base*walk_stride;
        if (f) {
            unsigned len=n*walk_stride;
            if (cz_read(f,s->page,len)!=(ssize_t)len ||
                crc(rows,len)!=r32(walk_index+8*page+4) ||
                r32(rows)!=r32(walk_index+8*page) || !walk_ordered(rows,36,n) ||
                (page+1<walk_pages && r32(rows+36*(n-1))>=r32(walk_index+8*(page+1)))) goto done;
        }
        for (unsigned i=0;i<n;i++) {
            const u8 *r=rows+i*walk_stride;
            for (unsigned j=4;j<walk_stride;j+=16) {
                u32 off=r32(r+j), field=r32(r+j+4), size=r32(r+j+8);
                if (!(off|field|size|r32(r+j+12))) continue;
                u32 shard=field>>22, len=field&0x3fffff;
                if (!len || size<8 || size>WALK_LIMIT || shard>=1000 ||
                    (walk_split && off<16) || (u64)off+len>(walk_paged?4u:512u)*1024*1024) goto done;
                if (off+len>s->ends[shard]) s->ends[shard]=off+len;
                if (!walk_split || j==4) s->names++;
                if (!walk_split || j==20) s->paths++;
            }
        }
        if (!(page%16)) cz_yield();
    }
    if (f) { cz_close(f); f=NULL; }
    for (unsigned i=0;i<1000;i++) if (s->ends[i]) {
        char path[64];
        snprintf(path,sizeof path,JAPAN_DIR "%c%03u.bin",walk_paged?'u':walk_split?'v':'w',i);
        int rc=cz_open(path,CZ_O_RDONLY,&f);
        if (rc<0) return rc==-CZ_ENOENT ? "missing file" : "unreadable";
        u8 h[16];
        error="short file";
        if (cz_fsize(f)<s->ends[i]) goto done;
        error="mix of builds";
        if (walk_split && (cz_read(f,h,16)!=16 ||
            memcmp(h,walk_paged?"JWS3":"JWS2",4) || r32(h+4)!=i ||
            memcmp(h+8,walk_id,8))) goto done;
        cz_close(f);
        f=NULL;
        cz_yield();
    }
    return "OK";
done:
    if (f) cz_close(f);
    return error;
}

static const char *check_search(sd_check_t *s)
{
    cz_file_t *f;
    int rc=cz_open(JAPAN_DIR "search.idx",CZ_O_RDONLY,&f);
    if (rc<0) return rc==-CZ_ENOENT ? "missing" : "unreadable";
    u8 *h=s->page;
    bool ok=cz_read(f,h,4096)==4096 && !memcmp(h,"JSI1",4) && r32(h+4)==4096 &&
            r32(h+8) && r32(h+8)<=524286 && r32(h+12)>=r32(h+8) &&
            (1+r32(h+8))*4096==cz_fsize(f) && crc(h,4092)==r32(h+4092);
    cz_close(f);
    if (!ok) return "bad index";
    if (r32(h+24) && (!walk_index || !walk_split || r32(h+24)!=(walk_paged?3u:2u) ||
        memcmp(h+16,walk_id,8))) return "walk mismatch";
    return "OK";
}

void cz_map_diagnose(char *text, size_t capacity)
{
    init_crc();
    sd_check_t *s=cz_calloc(1,sizeof(*s));
    if (!s) {
        snprintf(text,capacity,"Not enough memory");
        return;
    }
    const char *geo=check_geometry(s);
    memset(s->ends,0,sizeof s->ends);
    const char *walk=check_navigation(s);
    const char *search=check_search(s);
    char local[48];
    if (local_missing || local_corrupt || local_unsupported)
        snprintf(local,sizeof local,"Packs %d  miss %u bad %u unsup %u",pack_count,
                 local_missing,local_corrupt,local_unsupported);
    else snprintf(local,sizeof local,"Local packs %d",pack_count);
    snprintf(text,capacity,"Map %u  %s\nWalk %u  %s\nPOI %u  Paths %u\nSearch %s  3D %s\n%s",
             jp_cells,geo,walk_rows,walk,s->names,s->paths,search,
             cz_map_has_buildings()?"here":"-",local);
    cz_free(s);
}
#undef JAPAN_DIR
