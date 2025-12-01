#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>
#include <SDL2/SDL_mixer.h>
#include <SDL2/SDL_ttf.h>

#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>

#define WIDTH 2848
#define HEIGHT 512
#define FPS 60

#define MAX_PLAYER_BULLETS 256
#define MAX_ENEMY_BULLETS 128
#define MAX_ENEMIES 64
#define MAX_EXPLOSIONS 96
#define MAX_DROPS 16

#define EXP1_FRAMES 3
#define EXP2_FRAMES 8
#define MAX_BULLET_IMAGES 4

/* ----------------------
   Helper type wrappers
   ----------------------*/
typedef struct {
    SDL_Texture *tex;
    int w, h;
} Image;

typedef enum { DROP_FUEL=0, DROP_HEALTH=1, DROP_POWERUP=2 } DropType;

/* ----------------------
   Game objects
   ----------------------*/
typedef struct {
    float x, y;
    int w, h;
    int health;
    int damage;
    float vy;
    bool alive;
    Image *img;
    int type; // 1..3 for enemy kinds
    Uint32 last_shot_tick;
    Uint32 shoot_delay;
} Enemy;

typedef struct {
    float x, y;
    float vx, vy;
    int w, h;
    int damage;
    bool alive;
    Image *img;
    bool from_enemy;
} Bullet;

typedef struct {
    float x, y;
    int w, h;
    int health;
    int powerup; // count of powerup ammo
    float fuel; // 0..100
    bool alive;
    Image *img;
} Player;

typedef struct {
    bool alive;
    float x, y;
    float vy;
    int w, h;
    Image *img;
    DropType type;
} Drop;

typedef struct {
    bool alive;
    float x, y;
    int frame;
    int frame_count;
    Image *frames; /* pointer to frames array (contiguous) */
    Uint32 last_tick;
    int frame_delay; /* ms between frames */
    int w, h;
} Explosion;

/* ----------------------
   Game state globals
   ----------------------*/
SDL_Window *gWindow = NULL;
SDL_Renderer *gRenderer = NULL;

TTF_Font *gFontSmall = NULL;
TTF_Font *gFontBig = NULL;

Mix_Music *gMusic = NULL;
Mix_Chunk *gFXShoot = NULL;
Mix_Chunk *gFXClick = NULL;
Mix_Chunk *gFXCollision = NULL;
Mix_Chunk *gFXBlast = NULL;
Mix_Chunk *gFXFuel = NULL;

Image gImgPlayer = {0};
Image gImgLogo = {0};
Image gImgFighter = {0};
Image gImgBG = {0};
Image gImgClouds = {0};

Image gImgEnemies[3][2]; /* 3 types, 2 variants each */
Image gImgBullets[MAX_BULLET_IMAGES];
Image gImgFuel = {0};
Image gImgHealthPlane = {0}; /* plane.png for health spawn */
Image gImgPowerup = {0};

Image gExp1[EXP1_FRAMES];
Image gExp2[EXP2_FRAMES];

Player gPlayer;
Bullet gPlayerBullets[MAX_PLAYER_BULLETS];
Bullet gEnemyBullets[MAX_ENEMY_BULLETS];
Enemy gEnemies[MAX_ENEMIES];
Drop gDrops[MAX_DROPS];
Explosion gExplosions[MAX_EXPLOSIONS];

int gScore = 0;
int gLevel = 1;
int gPlaneDestroyCount = 0; /* count kills since last level bump / health spawn logic */
Uint32 gLastEnemySpawn = 0;
Uint32 gPlaneFrequency = 3000; /* ms between enemies initially */
bool gInvincible = false;
bool gMovingLeft = false, gMovingRight = false;

typedef enum { STATE_HOME=0, STATE_GAME=1, STATE_SCORE=2 } GameState;
GameState gState = STATE_HOME;

bool gSoundOn = true;

/* ----------------------
   Utility functions
   ----------------------*/
Uint32 get_ticks_ms() {
    return SDL_GetTicks();
}

void log_sdl_error(const char *msg) {
    fprintf(stderr, "%s: %s\n", msg, SDL_GetError());
}

void log_img_error(const char *msg) {
    fprintf(stderr, "%s: %s\n", msg, IMG_GetError());
}

void log_mix_error(const char *msg) {
    fprintf(stderr, "%s: %s\n", msg, Mix_GetError());
}

/* ----------------------
   Image loading & draw
   ----------------------*/
Image load_image(const char *path) {
    Image im = {0};
    SDL_Surface *surf = IMG_Load(path);
    if (!surf) {
        fprintf(stderr, "IMG_Load failed for %s -> %s\n", path, IMG_GetError());
        return im;
    }
    im.tex = SDL_CreateTextureFromSurface(gRenderer, surf);
    im.w = surf->w; im.h = surf->h;
    SDL_FreeSurface(surf);
    return im;
}

void draw_image(const Image *im, int x, int y, int w_override, int h_override) {
    if (!im || !im->tex) return;
    SDL_Rect dst;
    dst.x = x;
    dst.y = y;
    dst.w = (w_override > 0) ? w_override : im->w;
    dst.h = (h_override > 0) ? h_override : im->h;
    SDL_RenderCopy(gRenderer, im->tex, NULL, &dst);
}

/* ----------------------
   Collision helper (AABB)
   ----------------------*/
bool rect_collide(float x1,float y1,int w1,int h1, float x2,float y2,int w2,int h2) {
    if (x1 + w1 < x2) return false;
    if (x1 > x2 + w2) return false;
    if (y1 + h1 < y2) return false;
    if (y1 > y2 + h2) return false;
    return true;
}

/* ----------------------
   Reset / Init
   ----------------------*/
void reset_game_state() {
    /* Player */
    gPlayer.x = WIDTH / 2 - 32;
    gPlayer.y = HEIGHT - 100;
    if (gImgPlayer.w > 0 && gImgPlayer.h > 0) {
        float scale = 0.45f;
        gPlayer.w = (int)(gImgPlayer.w * scale);
        gPlayer.h = (int)(gImgPlayer.h * scale);
        if (gPlayer.w < 16) gPlayer.w = 16;
        if (gPlayer.h < 16) gPlayer.h = 16;
    } else {
        gPlayer.w = 40; gPlayer.h = 40;
    }
    gPlayer.health = 100;
    gPlayer.fuel = 100.0f;
    gPlayer.powerup = 0;
    gPlayer.alive = true;
    gPlayer.img = &gImgPlayer;

    /* arrays */
    for (int i=0;i<MAX_PLAYER_BULLETS;i++) gPlayerBullets[i].alive = false;
    for (int i=0;i<MAX_ENEMY_BULLETS;i++) gEnemyBullets[i].alive = false;
    for (int i=0;i<MAX_ENEMIES;i++) gEnemies[i].alive = false;
    for (int i=0;i<MAX_EXPLOSIONS;i++) gExplosions[i].alive = false;
    for (int i=0;i<MAX_DROPS;i++) gDrops[i].alive = false;

    gScore = 0;
    gLevel = 1;
    gPlaneDestroyCount = 0;
    gLastEnemySpawn = get_ticks_ms();
    gPlaneFrequency = 3000;
}

/* ----------------------
   Explosion system
   ----------------------*/
int spawn_explosion(Image *frames_arr, int frame_count, int cx, int cy, int w, int h, int frame_delay_ms) {
    for (int i=0;i<MAX_EXPLOSIONS;i++) {
        if (!gExplosions[i].alive) {
            gExplosions[i].alive = true;
            gExplosions[i].x = cx - w/2;
            gExplosions[i].y = cy - h/2;
            gExplosions[i].frame = 0;
            gExplosions[i].frame_count = frame_count;
            gExplosions[i].frames = frames_arr;
            gExplosions[i].last_tick = get_ticks_ms();
            gExplosions[i].frame_delay = frame_delay_ms;
            gExplosions[i].w = w;
            gExplosions[i].h = h;
            return i;
        }
    }
    return -1;
}

/* ----------------------
   Spawn enemies / drops
   ----------------------*/
bool any_enemy_alive() {
    for (int i=0;i<MAX_ENEMIES;i++) if (gEnemies[i].alive) return true;
    return false;
}

/* spawn single enemy; this implementation ensures only 1-2 active at a time depending on level */
int spawn_enemy_of_type(int type) {
    for (int i=0;i<MAX_ENEMIES;i++) {
        if (!gEnemies[i].alive) {
            Enemy *e = &gEnemies[i];
            e->alive = true;
            e->type = type;
            e->w = 48; e->h = 48;
            e->x = rand() % (WIDTH - e->w - 10) + 5;
            e->y = -50 - (rand()%60);
            e->last_shot_tick = get_ticks_ms();
            e->shoot_delay = 800 + rand()%1200; /* milliseconds */
            switch (type) {
                case 1: e->health = 20 + rand()%6; e->vy = 0.6f + ((rand()%40)/100.0f); e->damage = 6; break;
                case 2: e->health = 30 + rand()%10; e->vy = 0.8f + ((rand()%50)/100.0f); e->damage = 8; break;
                case 3: e->health = 50 + rand()%20; e->vy = 1.0f + ((rand()%60)/100.0f); e->damage = 12; break;
                default: e->health = 25; e->vy = 0.7f; e->damage = 6; break;
            }
            /* image variant: pick one of two available */
            int var = rand()%2;
            e->img = &gImgEnemies[type-1][var];
            return i;
        }
    }
    return -1;
}

void spawn_fuel_drop_at(float cx, float cy) {
    for (int i=0;i<MAX_DROPS;i++) {
        if (!gDrops[i].alive) {
            gDrops[i].alive = true;
            gDrops[i].x = cx - (gImgFuel.w>0? gImgFuel.w/4 : 12);
            gDrops[i].y = cy;
            gDrops[i].vy = 1.5f;
            gDrops[i].w = (gImgFuel.w>0? gImgFuel.w/2 : 24);
            gDrops[i].h = (gImgFuel.h>0? gImgFuel.h/2 : 24);
            gDrops[i].img = &gImgFuel;
            gDrops[i].type = DROP_FUEL;
            return;
        }
    }
}

void spawn_health_plane_at(float cx, float cy) {
    for (int i=0;i<MAX_DROPS;i++) {
        if (!gDrops[i].alive) {
            gDrops[i].alive = true;
            gDrops[i].x = cx - (gImgHealthPlane.w>0? gImgHealthPlane.w/4 : 12);
            gDrops[i].y = cy;
            gDrops[i].vy = 1.2f;
            gDrops[i].w = (gImgHealthPlane.w>0? gImgHealthPlane.w/2 : 28);
            gDrops[i].h = (gImgHealthPlane.h>0? gImgHealthPlane.h/2 : 28);
            gDrops[i].img = &gImgHealthPlane;
            gDrops[i].type = DROP_HEALTH;
            return;
        }
    }
}

void spawn_powerup_at(float cx, float cy) {
    for (int i=0;i<MAX_DROPS;i++) {
        if (!gDrops[i].alive) {
            gDrops[i].alive = true;
            gDrops[i].x = cx - (gImgPowerup.w>0? gImgPowerup.w/4 : 12);
            gDrops[i].y = cy;
            gDrops[i].vy = 1.8f;
            gDrops[i].w = (gImgPowerup.w>0? gImgPowerup.w/2 : 22);
            gDrops[i].h = (gImgPowerup.h>0? gImgPowerup.h/2 : 22);
            gDrops[i].img = &gImgPowerup;
            gDrops[i].type = DROP_POWERUP;
            return;
        }
    }
}

/* ----------------------
   Shooting
   ----------------------*/
void player_shoot() {
    /* single bullet from player center (unless powerup or invincible multi-shot) */
    int cx = (int)(gPlayer.x + gPlayer.w/2);
    int cy = (int)gPlayer.y;
    /* Use the first bullet image as default */
    Image *bullet_img = &gImgBullets[0];

    if (gPlayer.powerup > 0) {
        /* multi-shot cone (3 bullets) */
        for (int j=-1;j<=1;j++){
            for (int i=0;i<MAX_PLAYER_BULLETS;i++){
                if (!gPlayerBullets[i].alive){
                    gPlayerBullets[i].alive = true;
                    gPlayerBullets[i].w = (bullet_img->w>0? bullet_img->w/2 : 6);
                    gPlayerBullets[i].h = (bullet_img->h>0? bullet_img->h/2 : 12);
                    gPlayerBullets[i].x = cx + j * 10 - gPlayerBullets[i].w/2;
                    gPlayerBullets[i].y = cy;
                    gPlayerBullets[i].vx = j * 1.2f;
                    gPlayerBullets[i].vy = -8.5f;
                    gPlayerBullets[i].damage = 10;
                    gPlayerBullets[i].img = bullet_img;
                    gPlayerBullets[i].from_enemy = false;
                    break;
                }
            }
        }
        if (!gInvincible) gPlayer.powerup--;
    } else {
        /* single centered shot */
        for (int i=0;i<MAX_PLAYER_BULLETS;i++){
            if (!gPlayerBullets[i].alive){
                gPlayerBullets[i].alive = true;
                gPlayerBullets[i].w = (bullet_img->w>0? bullet_img->w/2 : 6);
                gPlayerBullets[i].h = (bullet_img->h>0? bullet_img->h/2 : 12);
                gPlayerBullets[i].x = cx - gPlayerBullets[i].w/2;
                gPlayerBullets[i].y = cy;
                gPlayerBullets[i].vx = 0.0f;
                gPlayerBullets[i].vy = -9.0f;
                gPlayerBullets[i].damage = 12;
                gPlayerBullets[i].img = bullet_img;
                gPlayerBullets[i].from_enemy = false;
                break;
            }
        }
    }

    if (gInvincible) {
        /* extra cheat barrage */
        for (int dx=-3; dx<=3; dx++){
            for (int i=0;i<MAX_PLAYER_BULLETS;i++){
                if (!gPlayerBullets[i].alive){
                    gPlayerBullets[i].alive = true;
                    gPlayerBullets[i].w = (bullet_img->w>0? bullet_img->w/2 : 6);
                    gPlayerBullets[i].h = (bullet_img->h>0? bullet_img->h/2 : 12);
                    gPlayerBullets[i].x = cx + dx*6 - gPlayerBullets[i].w/2;
                    gPlayerBullets[i].y = cy;
                    gPlayerBullets[i].vx = dx * 0.8f;
                    gPlayerBullets[i].vy = -12.0f;
                    gPlayerBullets[i].damage = 25;
                    gPlayerBullets[i].img = bullet_img;
                    gPlayerBullets[i].from_enemy = false;
                    break;
                }
            }
        }
    }

    if (gFXShoot && gSoundOn) Mix_PlayChannel(-1, gFXShoot, 0);
}

/* Enemy fires a bullet downward */
void enemy_fire(Enemy *e) {
    if (!e) return;
    /* find first free enemy bullet */
    for (int i=0;i<MAX_ENEMY_BULLETS;i++){
        if (!gEnemyBullets[i].alive){
            gEnemyBullets[i].alive = true;
            gEnemyBullets[i].w = 6; gEnemyBullets[i].h = 12;
            gEnemyBullets[i].x = e->x + e->w/2 - gEnemyBullets[i].w/2;
            gEnemyBullets[i].y = e->y + e->h;
            gEnemyBullets[i].vx = 0.0f;
            gEnemyBullets[i].vy = 4.0f + (e->type * 0.2f);
            gEnemyBullets[i].damage = e->damage;
            gEnemyBullets[i].img = NULL; /* default rectangle */
            gEnemyBullets[i].from_enemy = true;
            break;
        }
    }
}

/* ----------------------
   Update functions
   ----------------------*/
void update_player_bullets() {
    for (int i=0;i<MAX_PLAYER_BULLETS;i++){
        if (!gPlayerBullets[i].alive) continue;
        gPlayerBullets[i].x += gPlayerBullets[i].vx;
        gPlayerBullets[i].y += gPlayerBullets[i].vy;
        if (gPlayerBullets[i].y < -32 || gPlayerBullets[i].x < -32 || gPlayerBullets[i].x > WIDTH + 32) {
            gPlayerBullets[i].alive = false;
        }
    }
}

void update_enemy_bullets() {
    for (int i=0;i<MAX_ENEMY_BULLETS;i++){
        if (!gEnemyBullets[i].alive) continue;
        gEnemyBullets[i].x += gEnemyBullets[i].vx;
        gEnemyBullets[i].y += gEnemyBullets[i].vy;
        if (gEnemyBullets[i].y > HEIGHT + 40) gEnemyBullets[i].alive = false;
    }
}

void update_enemies() {
    Uint32 now = get_ticks_ms();
    for (int i=0;i<MAX_ENEMIES;i++){
        if (!gEnemies[i].alive) continue;
        Enemy *e = &gEnemies[i];
        /* basic movement */
        e->y += e->vy;
        /* slight horizontal wobble */
        e->x += ((rand()%3) - 1) * 0.4f;

        /* clamp inside screen horizontally */
        if (e->x < 0) e->x = 0;
        if (e->x + e->w > WIDTH) e->x = WIDTH - e->w;

        /* offscreen -> die */
        if (e->y > HEIGHT + 80) {
            e->alive = false;
            continue;
        }

        /* shooting logic */
        if (now - e->last_shot_tick >= e->shoot_delay) {
            enemy_fire(e);
            e->last_shot_tick = now;
            /* small randomize of next delay */
            e->shoot_delay = 600 + rand()%1400;
        }
    }
}
void update_explosions() {
    Uint32 now = get_ticks_ms();
    for (int i=0;i<MAX_EXPLOSIONS;i++){
        if (!gExplosions[i].alive) continue;
        Explosion *ex = &gExplosions[i];
        if ((int)(now - ex->last_tick) >= ex->frame_delay) {
            ex->frame++;
            ex->last_tick = now;
            if (ex->frame >= ex->frame_count) {
                ex->alive = false;
            }
        }
    }
}
void update_drops() {
    for (int i=0;i<MAX_DROPS;i++){
        if (!gDrops[i].alive) continue;
        gDrops[i].y += gDrops[i].vy;
        if (gDrops[i].y > HEIGHT + 40) gDrops[i].alive = false;
    }
}
void process_collisions_and_pickups() {
    /* enemy bullets -> player */
    for (int i=0;i<MAX_ENEMY_BULLETS;i++){
        if (!gEnemyBullets[i].alive) continue;
        Bullet *b = &gEnemyBullets[i];
        if (rect_collide(b->x, b->y, b->w, b->h, gPlayer.x, gPlayer.y, gPlayer.w, gPlayer.h)) {
            if (!gInvincible) {
                gPlayer.health -= b->damage;
            }
            /* small explosion at bullet */
            spawn_explosion(gExp1, EXP1_FRAMES, (int)(b->x + b->w/2), (int)(b->y + b->h/2), 18, 18, 40);
            b->alive = false;
            if (gFXCollision && gSoundOn) Mix_PlayChannel(-1, gFXCollision, 0);
        }
    }

    /* player bullets -> enemies */
    for (int bi=0; bi<MAX_PLAYER_BULLETS; bi++) {
        if (!gPlayerBullets[bi].alive) continue;
        Bullet *pb = &gPlayerBullets[bi];
        for (int ei=0; ei<MAX_ENEMIES; ei++) {
            if (!gEnemies[ei].alive) continue;
            Enemy *en = &gEnemies[ei];
            if (rect_collide(pb->x, pb->y, pb->w, pb->h, en->x, en->y, en->w, en->h)) {
                /* apply damage */
                int dmg = pb->damage;
                if (gInvincible) dmg = 1000;
                en->health -= dmg;
                /* small impact explosion */
                spawn_explosion(gExp1, EXP1_FRAMES, (int)(pb->x + pb->w/2), (int)(pb->y + pb->h/2), 20, 20, 40);
                pb->alive = false;
                if (gFXCollision && gSoundOn) Mix_PlayChannel(-1, gFXCollision, 0);

                if (en->health <= 0) {
                    /* enemy died */
                    spawn_explosion(gExp2, EXP2_FRAMES, (int)(en->x + en->w/2), (int)(en->y + en->h/2), 64, 64, 60);
                    if (gFXBlast && gSoundOn) Mix_PlayChannel(-1, gFXBlast, 0);
                    en->alive = false;
                    gScore += 50;
                    gPlaneDestroyCount++;

                    /* spawn drops */
                    double r = (double)rand() / (double)RAND_MAX;
                    if (r >= 0.9) spawn_powerup_at(en->x + en->w/2, en->y + en->h/2);
                    else if (r >= 0.3) spawn_fuel_drop_at(en->x + en->w/2, en->y + en->h/2);

                    /* EVERY 3 kills spawn health-plane */
                    if (gPlaneDestroyCount % 3 == 0) {
                        spawn_health_plane_at(en->x + en->w/2, en->y + en->h/2);
                    }
                } else {
                    gScore += 5;
                }
                break; /* bullet consumed, go to next bullet */
            }
        }
    }

    /* player collide with enemies */
    for (int ei=0; ei<MAX_ENEMIES; ei++) {
        if (!gEnemies[ei].alive) continue;
        Enemy *en = &gEnemies[ei];
        if (rect_collide(gPlayer.x, gPlayer.y, gPlayer.w, gPlayer.h, en->x, en->y, en->w, en->h)) {
            /* create big explosions for both */
            spawn_explosion(gExp2, EXP2_FRAMES, (int)(gPlayer.x + gPlayer.w/2), (int)(gPlayer.y + gPlayer.h/2), 72, 72, 60);
            spawn_explosion(gExp2, EXP2_FRAMES, (int)(en->x + en->w/2), (int)(en->y + en->h/2), 72, 72, 60);
            en->alive = false;
            if (!gInvincible) {
                gPlayer.health = 0;
                gPlayer.alive = false;
            }
            if (gFXBlast && gSoundOn) Mix_PlayChannel(-1, gFXBlast, 0);
        }
    }

    /* drops -> player */
    for (int i=0;i<MAX_DROPS;i++){
        if (!gDrops[i].alive) continue;
        Drop *d = &gDrops[i];
        if (rect_collide(d->x, d->y, d->w, d->h, gPlayer.x, gPlayer.y, gPlayer.w, gPlayer.h)) {
            if (d->type == DROP_FUEL) {
                if (!gInvincible) {
                    gPlayer.fuel += 25.0f;
                    if (gPlayer.fuel > 100.0f) gPlayer.fuel = 100.0f;
                }
                if (gFXFuel && gSoundOn) Mix_PlayChannel(-1, gFXFuel, 0);
            } else if (d->type == DROP_HEALTH) {
                if (!gInvincible) {
                    gPlayer.health += 25;
                    if (gPlayer.health > 100) gPlayer.health = 100;
                }
                if (gFXFuel && gSoundOn) Mix_PlayChannel(-1, gFXFuel, 0);
            } else if (d->type == DROP_POWERUP) {
                gPlayer.powerup += 2;
                if (gFXFuel && gSoundOn) Mix_PlayChannel(-1, gFXFuel, 0);
            }
            d->alive = false;
        }
    }

    /* fuel drain & invincible re-fill */
    if (!gInvincible) {
        gPlayer.fuel -= 0.05f;
    } else {
        gPlayer.health = 100;
        gPlayer.fuel = 100.0f;
        gPlayer.powerup = 99;
    }

    /* check game over by fuel */
    if (gPlayer.fuel <= -10 && !gInvincible) {
        gPlayer.alive = false;
    }
}

/* ----------------------
   Renderers (home/game/score)
   ----------------------*/
void render_home() {
    /* background */
    SDL_SetRenderDrawColor(gRenderer, 10, 10, 20, 255);
    SDL_RenderClear(gRenderer);

    /* logo & fighter */
    if (gImgLogo.tex) draw_image(&gImgLogo, 24, 48, 0, 0);
    if (gImgFighter.tex) draw_image(&gImgFighter, WIDTH/2 - (gImgFighter.w/4), HEIGHT/2 - 16, gImgFighter.w/2, gImgFighter.h/2);

    /* tap to play text */
    if (gFontSmall) {
        SDL_Color c = {255,255,255,255};
        SDL_Surface *s = TTF_RenderText_Blended(gFontSmall, "Tap To Play", c);
        if (s) {
            SDL_Texture *t = SDL_CreateTextureFromSurface(gRenderer, s);
            SDL_Rect dst = { WIDTH/2 - s->w/2, HEIGHT - 64, s->w, s->h };
            SDL_RenderCopy(gRenderer, t, NULL, &dst);
            SDL_DestroyTexture(t);
            SDL_FreeSurface(s);
        }
    }
}

void render_game() {
    /* bg or black */
    if (gImgBG.tex) draw_image(&gImgBG, 0, 0, WIDTH, HEIGHT);
    else {
        SDL_SetRenderDrawColor(gRenderer, 0,0,0,255);
        SDL_RenderClear(gRenderer);
    }

    /* clouds overlay */
    if (gImgClouds.tex) draw_image(&gImgClouds, 0, 64, WIDTH, gImgClouds.h/1);

    /* player */
    if (gPlayer.img && gPlayer.img->tex) {
        SDL_Rect pd = { (int)gPlayer.x, (int)gPlayer.y, gPlayer.w, gPlayer.h };
        SDL_RenderCopy(gRenderer, gPlayer.img->tex, NULL, &pd);
    } else {
        SDL_SetRenderDrawColor(gRenderer, 0,255,0,255);
        SDL_Rect pr = { (int)gPlayer.x, (int)gPlayer.y, gPlayer.w, gPlayer.h };
        SDL_RenderFillRect(gRenderer, &pr);
    }

    /* player bullets */
    for (int i=0;i<MAX_PLAYER_BULLETS;i++){
        if (!gPlayerBullets[i].alive) continue;
        if (gPlayerBullets[i].img && gPlayerBullets[i].img->tex) {
            SDL_Rect bd = { (int)gPlayerBullets[i].x, (int)gPlayerBullets[i].y, gPlayerBullets[i].w, gPlayerBullets[i].h };
            SDL_RenderCopy(gRenderer, gPlayerBullets[i].img->tex, NULL, &bd);
        } else {
            SDL_SetRenderDrawColor(gRenderer, 255,255,0,255);
            SDL_Rect bd = { (int)gPlayerBullets[i].x, (int)gPlayerBullets[i].y, gPlayerBullets[i].w, gPlayerBullets[i].h };
            SDL_RenderFillRect(gRenderer, &bd);
        }
    }

    /* enemy bullets */
    for (int i=0;i<MAX_ENEMY_BULLETS;i++){
        if (!gEnemyBullets[i].alive) continue;
        if (gEnemyBullets[i].img && gEnemyBullets[i].img->tex) {
            SDL_Rect eb = { (int)gEnemyBullets[i].x, (int)gEnemyBullets[i].y, gEnemyBullets[i].w, gEnemyBullets[i].h };
            SDL_RenderCopy(gRenderer, gEnemyBullets[i].img->tex, NULL, &eb);
        } else {
            SDL_SetRenderDrawColor(gRenderer, 30,144,255,255);
            SDL_Rect eb = { (int)gEnemyBullets[i].x, (int)gEnemyBullets[i].y, gEnemyBullets[i].w, gEnemyBullets[i].h };
            SDL_RenderFillRect(gRenderer, &eb);
        }
    }

    /* enemies */
    for (int i=0;i<MAX_ENEMIES;i++){
        if (!gEnemies[i].alive) continue;
        if (gEnemies[i].img && gEnemies[i].img->tex) {
            SDL_Rect ed = { (int)gEnemies[i].x, (int)gEnemies[i].y, gEnemies[i].w, gEnemies[i].h };
            SDL_RenderCopy(gRenderer, gEnemies[i].img->tex, NULL, &ed);
        } else {
            SDL_SetRenderDrawColor(gRenderer, 255,0,0,255);
            SDL_Rect ed = { (int)gEnemies[i].x, (int)gEnemies[i].y, gEnemies[i].w, gEnemies[i].h };
            SDL_RenderFillRect(gRenderer, &ed);
        }
    }

    /* drops */
    for (int i=0;i<MAX_DROPS;i++){
        if (!gDrops[i].alive) continue;
        if (gDrops[i].img && gDrops[i].img->tex) {
            SDL_Rect dd = { (int)gDrops[i].x, (int)gDrops[i].y, gDrops[i].w, gDrops[i].h };
            SDL_RenderCopy(gRenderer, gDrops[i].img->tex, NULL, &dd);
        } else {
            SDL_SetRenderDrawColor(gRenderer, 255,255,255,255);
            SDL_Rect dd = { (int)gDrops[i].x, (int)gDrops[i].y, gDrops[i].w, gDrops[i].h };
            SDL_RenderFillRect(gRenderer, &dd);
        }
    }

    /* explosions */
    for (int i=0;i<MAX_EXPLOSIONS;i++){
        if (!gExplosions[i].alive) continue;
        Explosion *ex = &gExplosions[i];
        int f = ex->frame;
        if (f < 0) f = 0;
        if (f >= ex->frame_count) f = ex->frame_count - 1;
        Image *frame_img = &ex->frames[f];
        if (frame_img->tex) {
            SDL_Rect xd = { (int)ex->x, (int)ex->y, ex->w, ex->h };
            SDL_RenderCopy(gRenderer, frame_img->tex, NULL, &xd);
        } else {
            SDL_SetRenderDrawColor(gRenderer, 255,128,0,255);
            SDL_Rect xd = { (int)ex->x, (int)ex->y, ex->w, ex->h };
            SDL_RenderFillRect(gRenderer, &xd);
        }
    }

    /* HUD: fuel & health bars */
    SDL_Rect fuel_bg = {30, 20, 100, 10};
    SDL_SetRenderDrawColor(gRenderer, 255,255,255,255);
    SDL_RenderDrawRect(gRenderer, &fuel_bg);
    SDL_Rect fuel_fg = {30, 20, (int)gPlayer.fuel, 10};
    if (gPlayer.fuel <= 40) SDL_SetRenderDrawColor(gRenderer, 255,0,0,255);
    else SDL_SetRenderDrawColor(gRenderer, 0,255,0,255);
    SDL_RenderFillRect(gRenderer, &fuel_fg);

    SDL_Rect hp_bg = {30,32,100,10};
    SDL_SetRenderDrawColor(gRenderer, 255,255,255,255);
    SDL_RenderDrawRect(gRenderer, &hp_bg);
    SDL_Rect hp_fg = {30,32, gPlayer.health, 10};
    SDL_SetRenderDrawColor(gRenderer, 0,0,255,255);
    SDL_RenderFillRect(gRenderer, &hp_fg);

    /* small icon left */
    if (gImgPlayer.tex) draw_image(&gImgPlayer, 5, 12, 18, 18);

    /* score text */
    if (gFontSmall) {
        char buf[64];
        snprintf(buf, sizeof(buf), "%d", gScore);
        SDL_Color c = {255,0,0,255};
        SDL_Surface *s = TTF_RenderText_Blended(gFontSmall, buf, c);
        if (s) {
            SDL_Texture *t = SDL_CreateTextureFromSurface(gRenderer, s);
            SDL_Rect dst = { WIDTH - s->w - 8, 8, s->w, s->h };
            SDL_RenderCopy(gRenderer, t, NULL, &dst);
            SDL_DestroyTexture(t);
            SDL_FreeSurface(s);
        }
    }
}

void render_score() {
    SDL_SetRenderDrawColor(gRenderer, 10,10,20,255);
    SDL_RenderClear(gRenderer);

    if (gImgLogo.tex) draw_image(&gImgLogo, 24, 36, 0, 0);

    if (gFontBig) {
        SDL_Color c = {255,255,255,255};
        char buf[64];
        snprintf(buf, sizeof(buf), "Game Over");
        SDL_Surface *s = TTF_RenderText_Blended(gFontBig, buf, c);
        if (s) {
            SDL_Texture *t = SDL_CreateTextureFromSurface(gRenderer, s);
            SDL_Rect dst = { WIDTH/2 - s->w/2, HEIGHT/3, s->w, s->h };
            SDL_RenderCopy(gRenderer, t, NULL, &dst);
            SDL_DestroyTexture(t); SDL_FreeSurface(s);
        }

        char scorebuf[64];
        snprintf(scorebuf, sizeof(scorebuf), "Score: %d", gScore);
        SDL_Surface *s2 = TTF_RenderText_Blended(gFontSmall, scorebuf, c);
        if (s2) {
            SDL_Texture *t2 = SDL_CreateTextureFromSurface(gRenderer, s2);
            SDL_Rect dst2 = { WIDTH/2 - s2->w/2, HEIGHT/3 + 50, s2->w, s2->h };
            SDL_RenderCopy(gRenderer, t2, NULL, &dst2);
            SDL_DestroyTexture(t2); SDL_FreeSurface(s2);
        }
    }
}

/* ----------------------
   Main & resource load
   ----------------------*/
int main(int argc, char *argv[]) {
    (void)argc;(void)argv;
    srand((unsigned)time(NULL));

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_TIMER) != 0) {
        log_sdl_error("SDL_Init");
        return 1;
    }
    if (!(IMG_Init(IMG_INIT_PNG) & IMG_INIT_PNG)) {
        log_img_error("IMG_Init");
        /* continue even if warning */
    }
    if (TTF_Init() == -1) {
        fprintf(stderr, "TTF_Init error: %s\n", TTF_GetError());
    }
    if (Mix_OpenAudio(44100, MIX_DEFAULT_FORMAT, 2, 2048) < 0) {
        log_mix_error("Mix_OpenAudio");
    }

    gWindow = SDL_CreateWindow("Plane Game (SDL2 C) - Final", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, WIDTH, HEIGHT, SDL_WINDOW_SHOWN);
    if (!gWindow) {
        log_sdl_error("CreateWindow");
        return 1;
    }
    gRenderer = SDL_CreateRenderer(gWindow, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!gRenderer) {
        log_sdl_error("CreateRenderer");
        return 1;
    }

    /* load images - adjust paths if needed */
    gImgPlayer = load_image("assets/images/player1.png");
    gImgLogo = load_image("assets/images/logo.png");
    gImgFighter = load_image("assets/images/fighter.png");
    gImgBG = load_image("assets/images/bg.png");
    gImgClouds = load_image("assets/images/clouds.png");

    /* enemies (3 types, 2 variants each) */
    char bufpath[256];
    for (int t=0;t<3;t++){
        for (int v=0; v<2; v++){
            snprintf(bufpath, sizeof(bufpath), "assets/images/enemies/enemy%d-%d.png", t+1, v+1);
            gImgEnemies[t][v] = load_image(bufpath);
        }
    }

    /* bullets images */
    for (int i=0;i<MAX_BULLET_IMAGES;i++){
        snprintf(bufpath, sizeof(bufpath), "assets/images/bullets/red_fire.png", i+1);
        gImgBullets[i] = load_image(bufpath);
    }

    /* drops */
    gImgFuel = load_image("assets/images/fuel.png");
    gImgHealthPlane = load_image("assets/images/plane.png"); /* the health pickup image requested */
    gImgPowerup = load_image("assets/images/powerup.png");

    /* explosion frames */
    for (int i=0;i<EXP1_FRAMES;i++){
        snprintf(bufpath, sizeof(bufpath), "assets/images/explosion1/%d.png", i+1);
        gExp1[i] = load_image(bufpath);
    }
    for (int i=0;i<EXP2_FRAMES;i++){
        snprintf(bufpath, sizeof(bufpath), "assets/images/explosion2/%d.png", i+1);
        gExp2[i] = load_image(bufpath);
    }

    /* sounds/music */
    gFXShoot = Mix_LoadWAV("assets/audio/gunshot.wav");
    gFXClick = Mix_LoadWAV("assets/audio/click.wav");
    gFXCollision = Mix_LoadWAV("assets/audio/mini_exp.wav");
    gFXBlast = Mix_LoadWAV("assets/audio/blast.wav");
    gFXFuel = Mix_LoadWAV("assets/audio/fuel.wav");
    gMusic = Mix_LoadMUS("assets/audio/Defrini - Spookie.mp3");
    if (gMusic && gSoundOn) Mix_PlayMusic(gMusic, -1);
    Mix_VolumeMusic(32);

    /* fonts */
    gFontBig = TTF_OpenFont("assets/fonts/ghostclan.ttf", 28);
    gFontSmall = TTF_OpenFont("assets/fonts/DroneflyRegular-K78LA.ttf", 16);
    if (!gFontSmall) {
        fprintf(stderr, "Failed open font small: %s\n", TTF_GetError());
    }

    /* init game state */
    reset_game_state();

    /* main loop */
    bool running = true;
    Uint32 last_frame = get_ticks_ms();
    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) {
                running = false;
                break;
            }
            if (ev.type == SDL_KEYDOWN) {
                if (ev.key.keysym.sym == SDLK_ESCAPE || ev.key.keysym.sym == SDLK_q) {
                    running = false; break;
                }
                if (ev.key.keysym.sym == SDLK_c) {
                    gInvincible = !gInvincible;
                    printf("Cheat Invincible: %d\n", gInvincible);
                }
                if (gState == STATE_GAME) {
                    if (ev.key.keysym.sym == SDLK_LEFT) gMovingLeft = true;
                    if (ev.key.keysym.sym == SDLK_RIGHT) gMovingRight = true;
                    if (ev.key.keysym.sym == SDLK_SPACE) player_shoot();
                } else if (gState == STATE_HOME) {
                    if (ev.key.keysym.sym == SDLK_SPACE) {
                        if (gFXClick && gSoundOn) Mix_PlayChannel(-1, gFXClick, 0);
                        reset_game_state();
                        gState = STATE_GAME;
                    }
                } else if (gState == STATE_SCORE) {
                    if (ev.key.keysym.sym == SDLK_SPACE) {
                        if (gFXClick && gSoundOn) Mix_PlayChannel(-1, gFXClick, 0);
                        gState = STATE_HOME;
                    }
                }
            }
            if (ev.type == SDL_KEYUP) {
                if (ev.key.keysym.sym == SDLK_LEFT) gMovingLeft = false;
                if (ev.key.keysym.sym == SDLK_RIGHT) gMovingRight = false;
            }
            if (ev.type == SDL_MOUSEBUTTONDOWN) {
                int mx = ev.button.x, my = ev.button.y;
                if (gState == STATE_HOME) {
                    if (gFXClick && gSoundOn) Mix_PlayChannel(-1, gFXClick, 0);
                    reset_game_state();
                    gState = STATE_GAME;
                } else if (gState == STATE_GAME) {
                    /* clicking left/right moves, clicking on player shoots */
                    if (mx < WIDTH/2) gMovingLeft = true; else gMovingRight = true;
                    if (rect_collide((float)mx, (float)my, 1,1, gPlayer.x, gPlayer.y, gPlayer.w, gPlayer.h)) {
                        player_shoot();
                    }
                } else if (gState == STATE_SCORE) {
                    if (gFXClick && gSoundOn) Mix_PlayChannel(-1, gFXClick, 0);
                    gState = STATE_HOME;
                }
            }
            if (ev.type == SDL_MOUSEBUTTONUP) {
                gMovingLeft = gMovingRight = false;
            }
        } /* event loop end */

        /* fixed frame cap */
        Uint32 now = get_ticks_ms();
        if (now - last_frame < (1000 / FPS)) {
            SDL_Delay((1000 / FPS) - (now - last_frame));
            now = get_ticks_ms();
        }
        last_frame = now;

        /* Game update logic when in game state */
        if (gState == STATE_GAME) {
            /* spawn enemy by frequency and scheme by level */
            if (!any_enemy_alive()) {
                Uint32 tnow = get_ticks_ms();
                if (tnow - gLastEnemySpawn >= gPlaneFrequency) {
                    int t;
                    if (gLevel == 1) t = 1;
                    else if (gLevel == 2) t = 2;
                    else if (gLevel == 3) t = 3;
                    else t = (rand()%3)+1;
                    spawn_enemy_of_type(t);
                    gLastEnemySpawn = tnow;
                }
            }

            /* move player */
            if (gMovingLeft) gPlayer.x -= 3.5f;
            if (gMovingRight) gPlayer.x += 3.5f;
            if (gPlayer.x < 0) gPlayer.x = 0;
            if (gPlayer.x + gPlayer.w > WIDTH) gPlayer.x = WIDTH - gPlayer.w;

            /* update systems */
            update_player_bullets();
            update_enemy_bullets();
            update_enemies();
            update_explosions();
            update_drops();

            /* collisions & pickups */
            process_collisions_and_pickups();

            /* check game over */
         if (!gInvincible && gPlayer.health <= 0) {  // langsung pakai health
                gPlayer.alive = false;                   // pastikan player mati
                gState = STATE_SCORE;                     // langsung game over
}

            /* level up logic */
            if (gPlaneDestroyCount > 0) {
                if (gPlaneDestroyCount % 5 == 0 && gLevel < 5) {
                    gLevel++;
                    gPlaneDestroyCount = 0;
                    /* make enemies faster (reduce spawn interval) */
                    if (gPlaneFrequency > 1000) gPlaneFrequency -= 400;
                }
            }

            /* increment score over time */
            gScore++;
        }

        /* render based on state */
        if (gState == STATE_HOME) render_home();
        else if (gState == STATE_GAME) render_game();
        else if (gState == STATE_SCORE) render_score();

        /* present */
        SDL_RenderPresent(gRenderer);
    } /* main loop */

    /* cleanup resources */
    if (gImgPlayer.tex) SDL_DestroyTexture(gImgPlayer.tex);
    if (gImgLogo.tex) SDL_DestroyTexture(gImgLogo.tex);
    if (gImgFighter.tex) SDL_DestroyTexture(gImgFighter.tex);
    if (gImgBG.tex) SDL_DestroyTexture(gImgBG.tex);
    if (gImgClouds.tex) SDL_DestroyTexture(gImgClouds.tex);
    for (int t=0;t<3;t++) for (int v=0; v<2; v++) if (gImgEnemies[t][v].tex) SDL_DestroyTexture(gImgEnemies[t][v].tex);
    for (int i=0;i<MAX_BULLET_IMAGES;i++) if (gImgBullets[i].tex) SDL_DestroyTexture(gImgBullets[i].tex);
    if (gImgFuel.tex) SDL_DestroyTexture(gImgFuel.tex);
    if (gImgHealthPlane.tex) SDL_DestroyTexture(gImgHealthPlane.tex);
    if (gImgPowerup.tex) SDL_DestroyTexture(gImgPowerup.tex);
    for (int i=0;i<EXP1_FRAMES;i++) if (gExp1[i].tex) SDL_DestroyTexture(gExp1[i].tex);
    for (int i=0;i<EXP2_FRAMES;i++) if (gExp2[i].tex) SDL_DestroyTexture(gExp2[i].tex);

    if (gFXShoot) Mix_FreeChunk(gFXShoot);
    if (gFXClick) Mix_FreeChunk(gFXClick);
    if (gFXCollision) Mix_FreeChunk(gFXCollision);
    if (gFXBlast) Mix_FreeChunk(gFXBlast);
    if (gFXFuel) Mix_FreeChunk(gFXFuel);
    if (gMusic) Mix_FreeMusic(gMusic);

    if (gFontBig) TTF_CloseFont(gFontBig);
    if (gFontSmall) TTF_CloseFont(gFontSmall);

    if (gRenderer) SDL_DestroyRenderer(gRenderer);
    if (gWindow) SDL_DestroyWindow(gWindow);

    Mix_CloseAudio();
    TTF_Quit();
    IMG_Quit();
    SDL_Quit();

    return 0;
}
