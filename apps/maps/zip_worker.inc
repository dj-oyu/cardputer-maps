/* A one-cell step exposes one new strip, or two strips with a shared
 * corner. All row pointers borrow the current JPZ1 index until zip_stop.
 * Only the foreground publishes a plan. On the cooperative scheduler the
 * worker removes its row before the first call that may block or yield. */
static struct {
    cz_thread_t *thread;
    cz_waitq_t wake;
    const u8 *pending[5], *running;
    unsigned count;
    bool stop;
} zip_jobs;

static void zip_worker(void *unused)
{
    (void)unused;
    for (;;) {
        while (!zip_jobs.stop && !zip_jobs.count)
            cz_waitq_wait(&zip_jobs.wake, -1);
        if (zip_jobs.stop) return;
        const u8 *row=zip_jobs.pending[--zip_jobs.count];
        zip_jobs.running=row;
        if (!zip_cached(row)) zip_prefetch(row);
        zip_jobs.running=NULL;
        if (zip_jobs.count) cz_yield();
    }
}

static void zip_predict(int x, int y, int dx, int dy)
{
    /* Replace unstarted requests immediately on reversal or cancellation.
     * The one in-flight read can finish and remains useful on a return pan. */
    zip_jobs.count=0;
    if ((!dx && !dy) || !jp_zip || !jp_index || zip_jobs.stop ||
        dx < -1 || dx > 1 || dy < -1 || dy > 1) return;

    /* Visit the far corners first so the LIFO worker starts with the
     * cells straight ahead of the new centre. */
    for (int distance=2;distance>=1;--distance) {
        for (int j=-1;j<=1;++j) {
            for (int i=-1;i<=1;++i) {
                if (i*i+j*j!=distance) continue;
                int a=dx+i, b=dy+j;
                if (a>=-1 && a<=1 && b>=-1 && b<=1) continue;
                const u8 *row=jp_find(x+a,y+b);
                if (row && row!=zip_jobs.running && !zip_cached(row))
                    zip_jobs.pending[zip_jobs.count++]=row;
            }
        }
    }
    if (!zip_jobs.count) return;
    if (!zip_jobs.thread) {
        cz_waitq_init(&zip_jobs.wake);
        zip_jobs.thread=cz_thread_create("maps-zip",zip_worker,NULL,32*1024,CZ_PRIO_LOW);
        if (!zip_jobs.thread) {
            zip_jobs.count=0;
            return;
        }
    }
    cz_waitq_wake_one(&zip_jobs.wake);
}

static void zip_stop(void)
{
    if (zip_jobs.thread) {
        zip_jobs.stop=true;
        zip_jobs.count=0;
        cz_waitq_wake_one(&zip_jobs.wake);
        cz_thread_join(zip_jobs.thread);
    }
    memset(&zip_jobs,0,sizeof zip_jobs);
}
