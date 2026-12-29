/* Test builds only. No serial output or SD writes inside the timed trace. */
#ifdef CZ_MAP_DMA_PROBE
extern bool map_spi_dma_active(void);
#endif
typedef struct {
    bool reused;
    u32 bytes, copied;
    u32 draw, ready, lcd, triangles, hash, overlap, reads, evict, useful, miss;
} trace_frame_t;
static int tokyo_bench(cz_tty_t *tty, int argc, char **argv) {
    bool fast = argc >= 3 && !strcmp(argv[argc-1], "fast");
    if (fast) --argc;
    if ((argc != 2 && argc != 3) || map_profile_busy || streets.data)
        return 1;
    unsigned mode = argv[1][0] - '0';
    if (mode > 9 || argv[1][1])
        return 1;
    bool retain = mode >= 4;
#ifdef MT_BASE
    bool old_pack = false;
    if (argc == 3) {
        if (mode != 6 && mode != 9) return 1;
        old_pack = !strcmp(argv[2],"base") || !strcmp(argv[2],"cache");
        retain = !strcmp(argv[2],"cache") || !strcmp(argv[2],"both");
        if (!old_pack && !retain && strcmp(argv[2],"layout")) return 1;
    }
    baseline_pack = old_pack;
#else
    if (argc == 3) return 1;
#endif
    sd_stream_retain(retain);
    map_profile_busy = true;
    force_detail = mode == 3;
    /* 0..3 retain the original reader. 4 and 5 isolate placement and
     * pipelining. 6 and 7 add resident detail. 8 is its pixel oracle. */
    bool pipelined = mode == 5 || mode == 6 || mode == 9;
    sd_stream_optimize(mode >= 4);
    adaptive_lod = mode == 6 || mode == 7 || mode == 9;
    reference_lod = mode == 8;
    stream_mode = mode >= 4 ? 2 : force_detail ? 0 : mode;
    enum { FRAMES = 96 };
    trace_frame_t *log = cz_calloc(FRAMES, sizeof(*log));
    u16 *pix = cz_calloc(320 * 170, 2);
    int rc = 1;
    u64 t = cz_time_us();
    if (!log || !pix || !cz_map_open_city() || !city_file || !cz_display_is_on())
        goto done;
    u32 mount = cz_time_us() - t;
    cz_gfx_ctx_t ctx;
    cz_gfx_ctx_init(&ctx, pix, 320, 170, 1, NULL, NULL);
    cz_gfx_ctx_t *old = cz_gfx_ctx_bind(NULL, &ctx);
    cz_rect_t clip = {0, CZ_UI_APP_Y, 320, 170};
    cz_gfx_set_clip(&clip);
    map_profile_reset();
    cz_display_wait_idle();
    sd_stream_stats_t st = {0};
    cz_display_stats_t before, after;
    cz_display_get_stats(&before);
    unsigned i = 0, hash_us = 0, spi_start = 0, spi_end = 0, triple = 0;
    u64 start = cz_time_us();
    for (; i < FRAMES; i++) {
        trace_frame_t *v = &log[i];
        u32 reads = st.reads, evict = st.evictions, useful = st.pref_hits, miss = st.misses;
#ifdef CZ_MAP_DMA_PROBE
        if (i && map_spi_dma_active())
            spi_start++;
#endif
        t = cz_time_us();
        map_profile_draw(true, (mode == 9 ? 200 : 100) + i);
        v->draw = cz_time_us() - t;
#ifdef CZ_MAP_DMA_PROBE
        if (i && map_spi_dma_active())
            spi_end++;
        triple += triple_seen;
#endif
        v->reused = lod_reused;
        v->ready = prepare_us;
        v->triangles = building_triangles;
        v->overlap = dma_seen;
        if (stream_failures || !gpu_roads || !cz_display_is_on()) {
            rc = 2;
            break;
        }
        u64 l = cz_time_us();
        if (cz_display_flush(pix, &clip)) {
            rc = 3;
            break;
        }
        /* ST7789 stages a snapshot before flush returns. Its alternate
         * staging buffer allows this framebuffer to be reused immediately;
         * the next flush applies backpressure if the panel is still busy. */
        if (!pipelined)
            cz_display_wait_idle();
        v->lcd = cz_time_us() - l;
        u32 bytes = st.bytes, copied = st.scatter_bytes;
        sd_stream_stats(&st);
        v->bytes = st.bytes - bytes;
        v->copied = st.scatter_bytes - copied;
        v->reads = st.reads - reads;
        v->evict = st.evictions - evict;
        v->useful = st.pref_hits - useful;
        v->miss = st.misses - miss;
        if (!fast) {
            u64 h = cz_time_us();
            u32 hash = 2166136261u;
            for (int j = CZ_MAP_TOP * 320; j < CZ_MAP_BOTTOM * 320; j++)
                hash = (hash ^ pix[j]) * 16777619u;
            v->hash = hash;
            hash_us += cz_time_us() - h;
        }
        cz_yield();
    }
    /* Drain both workers even after a failed frame. Include the tail in
     * the wall clock so overlap cannot hide outstanding panel traffic. */
    u64 drain = cz_time_us();
    cz_display_wait_idle();
    u64 panel_done = cz_time_us();
    sd_stream_drain();
    u64 stop = cz_time_us();
    sd_stream_stats(&st);
    cz_display_get_stats(&after);
    if (i == FRAMES && !st.errors && after.errors == before.errors && cz_display_is_on() &&
        after.flushes_skipped == before.flushes_skipped)
        rc = 0;
    cz_display_flush(cz_gfx_ctx_default()->screen.fb, &clip);
    cz_display_wait_idle();
    cz_gfx_ctx_bind(NULL, old);
    cz_tty_printf(tty, "trace %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u\n", mode, mount,
                  st.reads, st.bytes, st.io_us, st.pref_reads, st.pref_bytes, st.pref_us, st.hits,
                  st.misses, st.pref_hits, st.evictions, st.wasted, st.wait_us, st.errors,
                  st.scatter_bytes, after.errors - before.errors,
                  after.flushes_skipped - before.flushes_skipped);
    cz_tty_printf(tty, "pipeline %u %u %u %u %u %u %u %u %u %u\n", (unsigned)(stop - start),
                  hash_us, (unsigned)(panel_done - drain), (unsigned)(stop - panel_done),
                  (unsigned)(after.busy_us - before.busy_us), after.flushes - before.flushes,
                  after.dma_chunks - before.dma_chunks, spi_start, spi_end, triple);
    for (unsigned j = 0; j < i; j++) {
        if (log[j].reused)
            cz_tty_printf(tty, "reuse %u\n", j);
        trace_frame_t *v = &log[j];
        cz_tty_printf(tty, "frame %u %u %u %u %u %u %u %u %u %u %08x\n", j, v->draw, v->ready,
                      v->lcd, v->triangles, v->overlap, v->reads, v->evict, v->useful, v->miss,
                      v->hash);
        cz_tty_printf(tty, "io %u %u %u %u\n", j, v->bytes, v->copied, v->evict);
    }
    if (rc)
        cz_tty_printf(tty, "fail frame=%u selected=%u\n", i, visible_chunks);
done:
    cz_map_close_city();
    cz_free(log);
    cz_free(pix);
    stream_mode = 2;
    sd_stream_optimize(true);
    sd_stream_retain(true);
#ifdef MT_BASE
    baseline_pack = false;
#endif
    adaptive_lod = true;
    reference_lod = false;
    force_detail = false;
    map_profile_busy = false;
    return rc;
}
CZ_SHELL_CMD(toktrace, "toktrace 0|1|2|3|4|5|6|7|8|9 [base|layout|cache|both] [fast]", tokyo_bench);
static int tokkey(cz_tty_t *tty, int argc, char **argv) {
    if (argc != 2 || !city_file || !map_profile_busy)
        return 1;
    char k = argv[1][0];
    if (k == 's') {
        cz_tty_printf(tty,"buildings loaded %u submitted %u\n", building_count, drawn_count);
        sd_stream_stats_t st;
        sd_stream_stats(&st);
        cz_tty_printf(tty, "tiles %u tris %u errors %u\n", visible_chunks, building_triangles,
                      stream_failures + st.errors);
        return 0;
    }
    int code = k == 'r'   ? CZ_KEY_RIGHT
               : k == 'l' ? CZ_KEY_LEFT
               : k == 'i' ? CZ_KEY_I
               : k == 'o' ? CZ_KEY_O
               : k == 'u' ? CZ_KEY_UP
               : k == 'd' ? CZ_KEY_DOWN
               : k == 'b' ? CZ_KEY_3
               : k == 'e' ? CZ_KEY_ESC
               : k == 'f' ? CZ_KEY_ENTER
               : k == 'g' ? CZ_KEY_G
                          : 0;
    if (!code)
        return 1;
    cz_key_event_t ev = {.code = code, .action = CZ_KEY_PRESSED};
    cz_ui_inject_key(&ev);
    return 0;
}
CZ_SHELL_CMD(tokkey, "tokkey r|l|i|o|u|d|b|e|f|g|s", tokkey);
