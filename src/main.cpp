#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <pthread.h>
#include <atomic>
#include <orbis/libkernel.h>
#include <orbis/VideoOut.h>
#include <orbis/AudioOut.h>
#include <orbis/Pad.h>
#include <orbis/UserService.h>
#include <orbis/SystemService.h>

static std::atomic<int> playing{0}, restart{0}, songSamples{0}, sfx{0}, sfxMiss{0};
static int user;
static void* audioThread(void*) {
    int port = sceAudioOutOpen(ORBIS_USER_SERVICE_USER_ID_SYSTEM, ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, 0, 256, 48000, ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
    FILE* f = fopen("/app0/assets/track1.wav", "rb");
    static int16_t buf[512];
    int left = 0, miss = 0;
    for (;;) {
        if (restart.exchange(0) && f) { fseek(f, 44, SEEK_SET); songSamples = 0; }
        memset(buf, 0, sizeof buf);
        if (playing && f) { size_t got = fread(buf, 4, 256, f); (void)got; songSamples += 256; }
        if (sfx.exchange(0)) { left = 4000; miss = sfxMiss; }
        for (int i = 0; i < 256 && left > 0; i++, left--) {
            int v = miss ? ((left / 200) & 1 ? 5000 : -5000) : (rand() % 12000 - 6000) * left / 4000;
            for (int c = 0; c < 2; c++) {
                int s = buf[i*2+c] + v;
                buf[i*2+c] = s > 32767 ? 32767 : s < -32768 ? -32768 : s;
            }
        }
        if (port < 0 || sceAudioOutOutput(port, buf) < 0) sceKernelUsleep(5333);
    }
    return 0;
}

struct Note { int ms, lane, row, color, dir, done; };
static Note notes[512]; static int count;
static void loadMap() {
    FILE* f = fopen("/app0/assets/beatmap.json", "r");
    if (!f) return;
    char l[200], col[8], dir[8];
    while (count < 512 && fgets(l, sizeof l, f)) {
        Note& n = notes[count];
        if (sscanf(l, "{\"time_ms\":%d,\"lane\":%d,\"row\":%d,\"color\":\"%7[A-Z]\",\"direction\":\"%7[A-Z]\"", &n.ms, &n.lane, &n.row, col, dir) != 5) continue;
        n.color = col[0] == 'B';
        n.dir = dir[0]=='U' ? 0 : dir[0]=='D' ? 1 : dir[0]=='L' ? 2 : dir[0]=='R' ? 3 : 4;
        count++;
    }
    fclose(f);
}


// Software 3D: draw at 960x540 in fast cached RAM, then upscale to the TV
static uint32_t bb[960*540];
static uint32_t dim(uint32_t c, float k) {
    return 0x80000000 | (int)((c>>16&255)*k)<<16 | (int)((c>>8&255)*k)<<8 | (int)((c&255)*k);
}
static void poly(const float* p, int n, uint32_t c, bool add = false) {
    float lo = 1e9f, hi = -1e9f;
    for (int i = 0; i < n; i++) { lo = fminf(lo, p[i*2+1]); hi = fmaxf(hi, p[i*2+1]); }
    for (int y = (int)fmaxf(lo, 0); y <= hi && y < 540; y++) {
        float a = 1e9f, b = -1e9f, m = y + .5f;
        for (int i = 0; i < n; i++) {
            const float *u = p+i*2, *v = p+(i+1)%n*2;
            if ((u[1] <= m) == (v[1] <= m)) continue;
            float x = u[0] + (v[0]-u[0])*(m-u[1])/(v[1]-u[1]);
            a = fminf(a, x); b = fmaxf(b, x);
        }
        for (int x = (int)fmaxf(a, 0); x < b && x < 960; x++) {
            uint32_t& d = bb[y*960+x];
            if (!add) { d = c; continue; }
            uint32_t r = (d&0xFF0000)+(c&0xFF0000), g = (d&0xFF00)+(c&0xFF00), bl = (d&255)+(c&255);
            d = 0x80000000 | (r > 0xFF0000 ? 0xFF0000 : r) | (g > 0xFF00 ? 0xFF00 : g) | (bl > 255 ? 255 : bl);
        }
    }
}
static void seg(float x0, float y0, float x1, float y1, float w, uint32_t c, bool add = false) {
    float dx = x1-x0, dy = y1-y0, l = sqrtf(dx*dx+dy*dy) + .001f, nx = -dy/l*w/2, ny = dx/l*w/2;
    float q[8] = {x0+nx,y0+ny, x1+nx,y1+ny, x1-nx,y1-ny, x0-nx,y0-ny};
    poly(q, 4, c, add);
}
static void glow(float x0, float y0, float x1, float y1, float w, uint32_t c) {
    seg(x0,y0,x1,y1, w*4, dim(c,.15f), true);
    seg(x0,y0,x1,y1, w*2, dim(c,.35f), true);
    seg(x0,y0,x1,y1, w, c);
}
static float px(float x, float z) { return 480 + x*350/(z+2); }
static float py(float y, float z) { return 270 - (y-.2f)*350/(z+2); }
static void glow3(float x0,float y0,float z0,float x1,float y1,float z1,float w,uint32_t c) {
    glow(px(x0,z0), py(y0,z0), px(x1,z1), py(y1,z1), w, c);
}
static void face(const float v[8][3], int a, int b, int c, int d, uint32_t col) {
    int id[4] = {a,b,c,d}; float q[8];
    for (int i = 0; i < 4; i++) { q[i*2] = px(v[id[i]][0], v[id[i]][2]); q[i*2+1] = py(v[id[i]][1], v[id[i]][2]); }
    poly(q, 4, col);
}
static void cube(float x, float y, float z, int dir, uint32_t c) {
    float v[8][3], s = .24f, fog = fminf(1, fmaxf(.25f, 1.3f - z/20));
    for (int i = 0; i < 8; i++) { v[i][0] = x + (i&1 ? s : -s); v[i][1] = y + (i&2 ? s : -s); v[i][2] = z + (i&4 ? s : -s); }
    c = dim(c, fog);
    if (x > s) face(v, 0,4,6,2, dim(c,.35f));
    if (x < -s) face(v, 1,5,7,3, dim(c,.35f));
    if (y + s < .2f) face(v, 2,3,7,6, dim(c,.8f));
    if (y - s > .2f) face(v, 0,1,5,4, dim(c,.25f));
    face(v, 0,1,3,2, dim(c,.6f));
    int e[5] = {0,1,3,2,0}; float f = z - s;
    for (int i = 0; i < 4; i++) glow3(v[e[i]][0],v[e[i]][1],f, v[e[i+1]][0],v[e[i+1]][1],f, 2, c);
    float X = px(x,f), Y = py(y,f), r = s*350/(f+2)*.7f;
    float dx = dir==2 ? -1 : dir==3 ? 1 : 0, dy = dir==0 ? -1 : dir==1 ? 1 : 0;
    if (dir == 4) { float q[8] = {X,Y-r/2, X+r/2,Y, X,Y+r/2, X-r/2,Y}; poly(q, 4, 0x80FFFFFF); }
    else { float t[6] = {X+dx*r,Y+dy*r, X-dy*r,Y+dx*r, X+dy*r,Y-dx*r}; poly(t, 3, 0x80FFFFFF); }
}
static void number(int n, int x, int y, uint32_t c) {
    static const int sg[10] = {63,6,91,79,102,109,125,7,127,111};
    static const int s[7][4] = {{0,0,1,0},{1,0,1,1},{1,1,1,2},{0,2,1,2},{0,1,0,2},{0,0,0,1},{0,1,1,1}};
    char t[16]; snprintf(t, sizeof t, "%d", n);
    for (int k = 0; t[k]; k++, x += 30)
        for (int i = 0; i < 7; i++) if (sg[t[k]-'0'] >> i & 1)
            glow(x+s[i][0]*18, y+s[i][1]*18, x+s[i][2]*18, y+s[i][3]*18, 4, c);
}
static float clampf(float v, float m) { return v < -m ? -m : v > m ? m : v; }
struct Part { float x, y, vx, vy, life; uint32_t c; };
static Part parts[240]; static int nextPart;

int main() {
    sceUserServiceInitialize(0); sceUserServiceGetInitialUser(&user);
    scePadInit(); int pad = scePadOpen(user, 0, 0, 0);
    sceAudioOutInit();
    loadMap();
    playing = 1; restart = 1;
    pthread_t th; pthread_create(&th, 0, audioThread, 0);

    int video = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, 0);
    off_t off; void* mem = 0;
    sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), 0x1000000, 0x200000, 3, &off);
    sceKernelMapDirectMemory(&mem, 0x1000000, 0x33, 0, off, 0x200000);
    void* bufs[2] = {mem, (char*)mem + 0x800000};
    OrbisVideoOutBufferAttribute attr;
    sceVideoOutSetBufferAttribute(&attr, 0x80000000, 1, 0, 1920, 1080, 1920);
    sceVideoOutRegisterBuffers(video, 0, bufs, 2, &attr);
    sceVideoOutSetFlipRate(video, 0);
    sceSystemServiceHideSplashScreen();

    enum { TITLE, CALIBRATE, PLAY, RESULTS } state = TITLE;
    int score = 0, combo = 0, health = 100; uint32_t prev = 0;
    float gx = 0, gy = 0, bx = 0, by = 0, ix = 1, iy = 1, sx[2] = {-.6f,.6f}, sy[2] = {0,0};
    uint64_t last = sceKernelGetProcessTime();
    for (int64_t frame = 1;; frame++) {
        uint64_t t = sceKernelGetProcessTime();
        float dt = fminf((t-last)/1e6f, .05f), clock = t/1e6f; last = t;
        OrbisPadData d; memset(&d, 0, sizeof d);
        bool ok = scePadReadState(pad, &d) == 0 && d.connected;
        uint32_t hit = ok ? d.buttons & ~prev : 0; prev = d.buttons;
        if (hit & ORBIS_PAD_BUTTON_SQUARE) ix = -ix;
        if (hit & ORBIS_PAD_BUTTON_TRIANGLE) iy = -iy;
        if (ok) {
            float wy = d.vel.y - by, wx = d.vel.x - bx;
            if (fabsf(wy) > .03f) gx = clampf(gx + ix*wy*dt*1.8f, 1.2f);
            if (fabsf(wx) > .03f) gy = clampf(gy + iy*wx*dt*1.8f, 1);
        }
        if (hit & ORBIS_PAD_BUTTON_CIRCLE) gx = gy = 0;
        float ox[2] = {sx[0],sx[1]}, oy[2] = {sy[0],sy[1]};
        for (int h = 0; h < 2; h++) {
            float ax = ok ? ((h ? d.rightStick.x : d.leftStick.x)-128)/128.f : 0;
            float ay = ok ? ((h ? d.rightStick.y : d.leftStick.y)-128)/128.f : 0;
            if (fabsf(ax) < .12f) ax = 0;
            if (fabsf(ay) < .12f) ay = 0;
            sx[h] = clampf((h ? .6f : -.6f) + gx + ax*1.1f, 1.6f);
            sy[h] = clampf(gy - ay, 1.1f);
        }
        if (hit & ORBIS_PAD_BUTTON_CROSS) {
            if (state == TITLE) state = CALIBRATE;
            else if (state == CALIBRATE) {   // hold still: zeroes gyro drift
                bx = d.vel.x; by = d.vel.y; gx = gy = 0;
                for (int i = 0; i < count; i++) notes[i].done = 0;
                score = combo = 0; health = 100;
                songSamples = 0; restart = 1; playing = 1; state = PLAY;
            } else if (state == RESULTS) { state = TITLE; restart = 1; playing = 1; }
        }
        if (hit & ORBIS_PAD_BUTTON_OPTIONS) { state = TITLE; restart = 1; playing = 1; }
        int now = (int)((int64_t)songSamples * 1000 / 48000);
        float beat = fmodf(now/468.75f, 1), pulse = 1 - beat;

        for (int y = 0; y < 540; y++) {
            uint32_t c = 0x80000000 | (6 + y/40)<<16 | 3<<8 | (14 + y/12);
            for (int x = 0; x < 960; x++) bb[y*960+x] = c;
        }
        for (int k = 11; k >= 0; k--) {   // neon tunnel rushing toward you
            float z = k*2 + 2 - fmodf(clock*6, 2);
            uint32_t c = dim(k & 1 ? 0x80FF2070 : 0x802080FF, (1 - z/26)*(.5f + .5f*pulse));
            glow3(-2.6f,-1.2f,z, -2.6f,1.8f,z, 2, c); glow3(2.6f,-1.2f,z, 2.6f,1.8f,z, 2, c);
            glow3(-2.6f,-1.2f,z, 2.6f,-1.2f,z, 1, c);
        }
        for (int i = -2; i <= 2; i++) glow3(i*.65f,-1.2f,0, i*.65f,-1.2f,22, 1, 0x80401890);

        if (state == PLAY) {
            for (int i = count-1; i >= 0; i--) {
                Note& n = notes[i];
                float z = (n.ms - now)*.012f, x = (n.lane-1.5f)*.6f, y = (n.row-1)*.6f;
                if (n.done || z > 22) continue;
                int h = n.color; uint32_t c = h ? 0x8020A0FF : 0x80FF2050;
                float mx = sx[h]-ox[h], my = sy[h]-oy[h], sp = sqrtf(mx*mx+my*my);
                bool touch = false;
                for (int k = 0; k <= 8; k++) touch |= fabsf(ox[h]+mx*k/8-x) < .35f && fabsf(oy[h]+my*k/8-y) < .35f;
                float along = n.dir==0 ? my : n.dir==1 ? -my : n.dir==2 ? -mx : n.dir==3 ? mx : sp;
                if (abs(n.ms-now) < 180 && touch && sp > dt*1.5f && along > sp*.4f) {
                    n.done = 1; combo++; score += 100*(combo < 8 ? 1 : combo < 16 ? 2 : 4);
                    if (health < 100) health += 2;
                    for (int k = 0; k < 40; k++, nextPart = (nextPart+1) % 240)
                        parts[nextPart] = {px(x,0), py(y,0), (float)(rand()%800-400), (float)(rand()%800-500), .6f, c};
                    sfxMiss = 0; sfx = 1; continue;
                }
                if (now - n.ms > 180) { n.done = 1; combo = 0; health -= 8; sfxMiss = 1; sfx = 1; continue; }
                if (z > -1) cube(x, y, z, n.dir, c);
            }
            if (now > 90000 || health <= 0) { state = RESULTS; playing = 0; }
            if (health > 0) glow(30, 515, 30 + health*2, 515, 8, 0x8030FF80);
        }
        for (Part& p : parts) if (p.life > 0) {
            p.life -= dt; p.x += p.vx*dt; p.y += p.vy*dt; p.vy += 600*dt;
            seg(p.x, p.y, p.x - p.vx*.03f, p.y - p.vy*.03f, 4, dim(p.c, p.life/.6f), true);
        }
        for (int h = 0; h < 2; h++) {
            uint32_t c = h ? 0x8020A0FF : 0x80FF2050;
            float hx = px(h ? .5f : -.5f, -.8f), hy = py(-.75f, -.8f), X = px(sx[h],0), Y = py(sy[h],0);
            float tr[6] = {hx,hy, px(ox[h],0),py(oy[h],0), X,Y}; poly(tr, 3, dim(c,.35f), true);
            glow(hx, hy, X, Y, 9, c); seg(hx, hy, X, Y, 3, 0x80FFFFFF);
            seg(hx, hy, hx+(X-hx)*.15f, hy+(Y-hy)*.15f, 16, 0x80606878);
        }
        if (state == TITLE) { glow(380,100,580,300,14,0x80FF2050); glow(580,100,380,300,14,0x8020A0FF); }
        if (state == CALIBRATE) { glow(450,200,510,200,4,0x80FFFFFF); glow(480,170,480,230,4,0x80FFFFFF); }
        if (state >= PLAY) { number(score, 30, 30, 0x80FFFFFF); number(combo, 850, 30, 0x80FFD040); }

        uint32_t* fb = (uint32_t*)bufs[frame & 1];
        for (int y = 0; y < 1080; y++) {
            uint32_t *out = fb + y*1920; const uint32_t* in = bb + (y/2)*960;
            for (int x = 0; x < 960; x++) { uint64_t two = in[x] | (uint64_t)in[x] << 32; memcpy(out + x*2, &two, 8); }
        }
        sceVideoOutSubmitFlip(video, frame & 1, ORBIS_VIDEO_OUT_FLIP_VSYNC, frame);
        OrbisVideoOutFlipStatus st;
        while (sceVideoOutGetFlipStatus(video, &st) == 0 && st.flipArg < frame) sceKernelUsleep(1000);
    }
}
