/* Test builds only. No serial output or SD writes inside the timed trace. */
typedef struct {
    u32 draw, ready, lcd, triangles, hash, overlap, reads, evict, useful, miss;
} trace_frame_t;
static int tokyo_bench(cz_tty_t *tty, int argc, char **argv) {
    if (argc != 2 || map_profile_busy || streets.data)
        return 1;
    unsigned mode = argv[1][0] - '0';
    if (mode > 3 || argv[1][1])
        return 1;
    map_profile_busy = true;
    force_detail = mode == 3;
    stream_mode = force_detail ? 0 : mode;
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
    unsigned i = 0;
    for (; i < FRAMES; i++) {
        trace_frame_t *v = &log[i];
        u32 reads = st.reads, evict = st.evictions, useful = st.pref_hits, miss = st.misses;
        t = cz_time_us();
        map_profile_draw(true, 100 + i);
        v->draw = cz_time_us() - t;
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
        cz_display_wait_idle();
        v->lcd = cz_time_us() - l;
        sd_stream_stats(&st);
        v->reads = st.reads - reads;
        v->evict = st.evictions - evict;
        v->useful = st.pref_hits - useful;
        v->miss = st.misses - miss;
        u32 hash = 2166136261u;
        for (int j = 34 * 320; j < 140 * 320; j++)
            hash = (hash ^ pix[j]) * 16777619u;
        v->hash = hash;
        cz_yield();
    }
    sd_stream_drain();
    sd_stream_stats(&st);
    cz_display_get_stats(&after);
    if (i == FRAMES && !st.errors && after.errors == before.errors)
        rc = 0;
    cz_display_flush(cz_gfx_ctx_default()->screen.fb, &clip);
    cz_display_wait_idle();
    cz_gfx_ctx_bind(NULL, old);
    cz_tty_printf(tty, "trace %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u\n", mode, mount,
                  st.reads, st.bytes, st.io_us, st.pref_reads, st.pref_bytes, st.pref_us, st.hits,
                  st.misses, st.pref_hits, st.evictions, st.wasted, st.wait_us, st.errors,
                  st.scatter_bytes, after.errors - before.errors,
                  after.flushes_skipped - before.flushes_skipped);
    for (unsigned j = 0; j < i; j++) {
        trace_frame_t *v = &log[j];
        cz_tty_printf(tty, "frame %u %u %u %u %u %u %u %u %u %u %08x\n", j, v->draw, v->ready,
                      v->lcd, v->triangles, v->overlap, v->reads, v->evict, v->useful, v->miss,
                      v->hash);
    }
    if (rc)
        cz_tty_printf(tty, "fail frame=%u selected=%u\n", i, visible_chunks);
done:
    cz_map_close_city();
    cz_free(log);
    cz_free(pix);
    stream_mode = 2;
    force_detail = false;
    map_profile_busy = false;
    return rc;
}
CZ_SHELL_CMD(toktrace, "toktrace 0|1|2|3", tokyo_bench);
static int tokkey(cz_tty_t *tty, int argc, char **argv) {
    if (argc != 2 || !city_file || !map_profile_busy)
        return 1;
    char k = argv[1][0];
    if (k == 's') {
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
