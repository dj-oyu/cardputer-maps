/* A one-cell step exposes one new strip, or two strips with a shared
 * corner. All row pointers borrow the current JPZ1 index until zip_stop.
 * Only the foreground publishes a plan. On the cooperative scheduler the
 * worker removes its row before the first call that may block or yield. */
static struct {
    cz_thread_t *thread;
    cz_waitq_t wake;
    /* Nine cells in the current square plus at most five in the next. */
    const u8 *pending[14], *running;
    /* A separate route plan survives per-frame camera direction changes. */
    const u8 *target, *route[9];
    unsigned urgent;
    unsigned count, attempted;
    int x, y, dx, dy;
    bool stop, warm;
} zip_jobs;

/* Every candidate is within a 5x5 square around the current centre. */
static unsigned zip_job_bit(const u8 *r)
{
    unsigned id=r32(r);
    int i=(int)(id&65535)-zip_jobs.x;
    int j=(int)(id>>16)-zip_jobs.y;
    return 1u<<((j+2)*5+i+2);
}

static void zip_worker(void *unused)
{
    (void)unused;
    for (;;) {
        while (!zip_jobs.stop && !zip_jobs.count && !zip_jobs.urgent)
            cz_waitq_wait(&zip_jobs.wake, -1);
        if (zip_jobs.stop) return;
        const u8 *row;
        if (zip_jobs.urgent) {
            row=zip_jobs.route[--zip_jobs.urgent];
        } else {
            row=zip_jobs.pending[--zip_jobs.count];
            /* Only camera jobs are guaranteed to be in its 5x5 mask. */
            zip_jobs.attempted|=zip_job_bit(row);
        }
        zip_jobs.running=row;
        if (!zip_cached(row)) zip_prefetch(row);
        /* The route can change while reading or inflating. */
        if (row==zip_jobs.target) zip_keep=zip_find(row);
        zip_jobs.running=NULL;
        if (zip_jobs.count || zip_jobs.urgent) cz_yield();
    }
}

static void zip_schedule(void)
{
    if (!zip_jobs.count && !zip_jobs.urgent) return;
    if (!zip_jobs.thread) {
        cz_waitq_init(&zip_jobs.wake);
        zip_jobs.thread=cz_thread_create("maps-zip",zip_worker,NULL,32*1024,CZ_PRIO_LOW);
        if (!zip_jobs.thread) {
            zip_jobs.count=zip_jobs.urgent=0;
            return;
        }
    }
    cz_waitq_wake_one(&zip_jobs.wake);
}

/* Navigation can run ahead of the current viewport. Use the immutable
 * directory for lookups, never opening files on the fix handler's stack.
 * The last row wins; already-running reads finish into the shared cache. */
static void zip_ahead(const u8 *target)
{
    if (target==zip_jobs.target) return;
    zip_jobs.target=target;
    zip_jobs.urgent=0;
    zip_keep=zip_find(target);
    if (!target || !jp_zip || !jp_index || zip_jobs.stop) return;
    unsigned id=r32(target);
    int x=id&65535, y=id>>16;
    /* LIFO: new centre before edge neighbours, corners last. */
    for (int rank=2;rank>=0;rank--) {
        for (int j=-1;j<=1;j++) for (int i=-1;i<=1;i++) {
            if (i*i+j*j!=rank) continue;
            const u8 *row=jp_find(x+i,y+j);
            if (!row || row==zip_jobs.running || zip_find(row)) continue;
            zip_jobs.route[zip_jobs.urgent++]=row;
        }
    }
    zip_schedule();
}

static void zip_plan(int x,int y,int dx,int dy,bool warm)
{
    bool same=x==zip_jobs.x && y==zip_jobs.y;
    if (same && zip_jobs.dx==dx && zip_jobs.dy==dy && zip_jobs.warm==warm)
        return;
    zip_jobs.count=0;
    if (!same) zip_jobs.attempted=0;
    zip_jobs.x=x;
    zip_jobs.y=y;
    zip_jobs.dx=dx;
    zip_jobs.dy=dy;
    zip_jobs.warm=warm;
    if ((!x && !y) || !jp_zip || !jp_index || zip_jobs.stop ||
        dx < -1 || dx > 1 || dy < -1 || dy > 1) return;

    /* Nearest to the predicted centre first, then the remaining neighbours.
     * Both squares are traversed once as a union. The worker pops from the
     * end, so insert the farthest cells first. */
    unsigned priority[14];
    for (int j=-2;j<=2;j++) {
        for (int i=-2;i<=2;i++) {
            int a=i-dx,b=j-dy;
            bool local=i>=-1 && i<=1 && j>=-1 && j<=1;
            if (local ? !warm : (a < -1 || a > 1 || b < -1 || b > 1)) continue;
            const u8 *row=jp_find(x+i,y+j);
            if (!row || row==zip_jobs.running || zip_cached(row) ||
                (zip_jobs.attempted & zip_job_bit(row))) continue;
            unsigned rank=a*a+b*b;
            unsigned k=zip_jobs.count++;
            while (k && priority[k-1]<rank) {
                priority[k]=priority[k-1];
                zip_jobs.pending[k]=zip_jobs.pending[k-1];
                --k;
            }
            priority[k]=rank;
            zip_jobs.pending[k]=row;
        }
    }
    zip_schedule();
}

static void zip_predict(int x,int y,int dx,int dy)
{
    if (!x && !y) zip_ahead(NULL);
    /* A neutral heading keeps the warm-up. Zero coordinates cancel it. */
    zip_plan(x,y,dx,dy,zip_jobs.warm && x==zip_jobs.x && y==zip_jobs.y);
}

static void zip_warm(int x,int y)
{
    bool same=x==zip_jobs.x && y==zip_jobs.y;
    zip_plan(x,y,same ? zip_jobs.dx : 0,same ? zip_jobs.dy : 0,true);
}

static void zip_prioritize(const u8 *row)
{
    for (unsigned k=0;k<zip_jobs.count;k++) {
        if (zip_jobs.pending[k]!=row) continue;
        unsigned last=zip_jobs.count-1;
        zip_jobs.pending[k]=zip_jobs.pending[last];
        zip_jobs.pending[last]=row;
        break;
    }
}

static void zip_stop(void)
{
    zip_ahead(NULL);
    if (zip_jobs.thread) {
        zip_jobs.stop=true;
        zip_jobs.count=0;
        cz_waitq_wake_one(&zip_jobs.wake);
        cz_thread_join(zip_jobs.thread);
    }
    memset(&zip_jobs,0,sizeof zip_jobs);
}
