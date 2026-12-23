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
    int port = sceAudioOutOpen(user, ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, 0, 256, 48000, ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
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
        sceAudioOutOutput(port, buf);
    }
    return 0;
}

static uint32_t* fb;
static void rect(int x, int y, int w, int h, uint32_t c) {
    for (int j = y < 0 ? 0 : y; j < y+h && j < 1080; j++)
        for (int i = x < 0 ? 0 : x; i < x+w && i < 1920; i++) fb[j*1920+i] = c;
}
static void line(float x0, float y0, float x1, float y1, int t, uint32_t c) {
    int n = (int)fmaxf(fabsf(x1-x0), fabsf(y1-y0)) / (t > 2 ? t/2 : 1) + 1;
    if (n > 3000) return;
    for (int i = 0; i <= n; i++)
        rect((int)(x0+(x1-x0)*i/n) - t/2, (int)(y0+(y1-y0)*i/n) - t/2, t, t, c);
}
static float px(float x, float z) { return 960 + x*700/(z+2); }
static float py(float y, float z) { return 540 - (y-.2f)*700/(z+2); }
// Seven-segment digits
static void number(int v, int x, int y, uint32_t c) {
    static const int seg[10] = {63,6,91,79,102,109,125,7,127,111};
    static const int s[7][4] = {{0,0,1,0},{1,0,1,1},{1,1,1,2},{0,2,1,2},{0,1,0,2},{0,0,0,1},{0,1,1,1}};
    char t[16]; snprintf(t, sizeof t, "%d", v);
    for (int k = 0; t[k]; k++, x += 60)
        for (int i = 0; i < 7; i++) if (seg[t[k]-'0'] >> i & 1)
            line(x+s[i][0]*36, y+s[i][1]*36, x+s[i][2]*36, y+s[i][3]*36, 8, c);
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

int main() {
    sceUserServiceInitialize(0); sceUserServiceGetInitialUser(&user);
    scePadInit(); int pad = scePadOpen(user, 0, 0, 0);
    sceAudioOutInit();
    pthread_t th; pthread_create(&th, 0, audioThread, 0);
    loadMap();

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
    int score = 0, combo = 0, health = 100; uint32_t prevButtons = 0;
    float gx = 0, gy = 0, sx[2] = {-.6f, .6f}, sy[2] = {0, 0};
    for (int64_t frame = 1;; frame++) {
        OrbisPadData d; memset(&d, 0, sizeof d);
        bool ok = scePadReadState(pad, &d) == 0 && d.connected;
        uint32_t hit = ok ? d.buttons & ~prevButtons : 0; prevButtons = d.buttons;
        if (ok) { gx -= d.vel.y / 60; gy += d.vel.x / 60; }
        if (hit & ORBIS_PAD_BUTTON_CIRCLE) gx = gy = 0;   // recentre
        float ox[2] = {sx[0], sx[1]}, oy[2] = {sy[0], sy[1]};
        for (int h = 0; h < 2; h++) {
            int ax = ok ? (h ? d.rightStick.x : d.leftStick.x) : 128;
            int ay = ok ? (h ? d.rightStick.y : d.leftStick.y) : 128;
            sx[h] = (h ? .6f : -.6f) + gx*1.5f + (ax-128)/128.f;
            sy[h] = gy*1.5f - (ay-128)/128.f;
        }
        if (hit & ORBIS_PAD_BUTTON_CROSS) {
            if (state == TITLE) state = CALIBRATE;
            else if (state == CALIBRATE) {
                for (int i = 0; i < count; i++) notes[i].done = 0;
                score = combo = 0; health = 100; gx = gy = 0;
                restart = 1; playing = 1; songSamples = 0; state = PLAY;
            } else if (state == RESULTS) state = TITLE;
        }
        if (hit & ORBIS_PAD_BUTTON_OPTIONS) { state = TITLE; playing = 0; }

        fb = (uint32_t*)bufs[frame & 1];
        rect(0, 0, 1920, 1080, 0x8008040F);
        for (int i = -4; i <= 4; i++) line(px(i*.6f,0), py(-1.2f,0), px(i*.6f,20), py(-1.2f,20), 2, 0x80402080);
        for (int z = 0; z <= 20; z += 2) line(px(-2.4f,z), py(-1.2f,z), px(2.4f,z), py(-1.2f,z), 2, 0x80402080);

        if (state == PLAY) {
            int now = (int)((int64_t)songSamples * 1000 / 48000);
            for (int i = count-1; i >= 0; i--) {
                Note& n = notes[i];
                float z = (n.ms - now) * .008f, x = (n.lane - 1.5f)*.6f, y = (n.row - 1)*.6f;
                if (n.done || z > 20) continue;
                int h = n.color;
                float mx = sx[h]-ox[h], my = sy[h]-oy[h], sp = sqrtf(mx*mx + my*my);
                bool touch = false;
                for (int k = 0; k <= 8; k++)
                    touch |= fabsf(ox[h]+mx*k/8 - x) < .3f && fabsf(oy[h]+my*k/8 - y) < .3f;
                float along = n.dir==0 ? my : n.dir==1 ? -my : n.dir==2 ? -mx : n.dir==3 ? mx : sp;
                if (abs(n.ms - now) < 180 && touch && sp > .04f && along > sp*.5f) {
                    n.done = 1; combo++; score += 100 * (combo < 8 ? 1 : combo < 16 ? 2 : 4);
                    if (health < 100) health += 2;
                    sfxMiss = 0; sfx = 1; continue;
                }
                if (now - n.ms > 180) { n.done = 1; combo = 0; health -= 8; sfxMiss = 1; sfx = 1; continue; }
                float X = px(x,z), Y = py(y,z), r = 160/(z+2);
                uint32_t c = h ? 0x8020A0FF : 0x80FF2050;
                rect(X-r, Y-r, r*2, r*2, c);
                if (n.dir == 4) rect(X-r/4, Y-r/4, r/2, r/2, 0x80FFFFFF);
                else {
                    float dx = n.dir==2 ? -1 : n.dir==3 ? 1 : 0, dy = n.dir==0 ? -1 : n.dir==1 ? 1 : 0;
                    float tx = X+dx*r*.7f, ty = Y+dy*r*.7f;
                    line(X-dx*r*.7f, Y-dy*r*.7f, tx, ty, 6, 0x80FFFFFF);
                    line(tx, ty, X+dy*r*.5f, Y+dx*r*.5f, 6, 0x80FFFFFF);
                    line(tx, ty, X-dy*r*.5f, Y-dx*r*.5f, 6, 0x80FFFFFF);
                }
            }
            if (now > 90000 || health <= 0) { state = RESULTS; playing = 0; }
            rect(60, 1020, health > 0 ? health*4 : 0, 20, 0x8030FF80);
        }
        for (int h = 0; h < 2; h++) {
            uint32_t c = h ? 0x8020C0FF : 0x80FF3060;
            float X = px(sx[h],0), Y = py(sy[h],0);
            line(h ? 1400 : 520, 1079, X, Y, 14, c);
            line(h ? 1400 : 520, 1079, X, Y, 4, 0x80FFFFFF);
            line(px(ox[h],0), py(oy[h],0), X, Y, 8, c);
        }
        if (state == TITLE) { // two crossed blades = press Cross
            line(760,250,1160,650,20,0x80FF2050); line(1160,250,760,650,20,0x8020A0FF);
        }
        if (state == CALIBRATE) { // crosshair: aim at TV, press Cross
            line(900,400,1020,400,6,0x80FFFFFF); line(960,340,960,460,6,0x80FFFFFF);
        }
        if (state >= PLAY) {
            number(score, 60, 60, 0x80FFFFFF);
            number(combo, 1600, 60, 0x80FFD040);
            number(combo < 8 ? 1 : combo < 16 ? 2 : 4, 1600, 160, 0x80A0A0A0);
        }
        sceVideoOutSubmitFlip(video, frame & 1, ORBIS_VIDEO_OUT_FLIP_VSYNC, frame);
        OrbisVideoOutFlipStatus st;
        while (sceVideoOutGetFlipStatus(video, &st) == 0 && st.flipArg < frame) sceKernelUsleep(1000);
    }
}
