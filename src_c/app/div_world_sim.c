/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#include <unistd.h>
#else
#define WIN32_LEAN_AND_MEAN
#include <io.h>
#include <windows.h>
#endif

#include "div_world_sim.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>

static void msg(char *out, size_t cap, const char *s) { if (out && cap) snprintf(out, cap, "%s", s); }
static double dist(double x, double y, double a, double b) { return hypot(x-a,y-b); }
static bool walk(div_world_sim_t *s, div_world_scene_t *scene, double x, double y);
static div_sim_entity_t *entity(div_world_sim_t *s, uint32_t id) { for(uint32_t i=0;i<s->entity_count;i++) if(s->entities[i].id==id) return &s->entities[i]; return NULL; }
typedef struct {
    double *x, *y;
    float *yaw;
} party_position_t;

static bool dk_controlled(const div_world_sim_t *s)
{
    return s->dk_joined && s->party_active == 1u;
}

static party_position_t party_position(div_world_sim_t *s, bool dk)
{
    return dk ? (party_position_t){&s->dkx, &s->dky, &s->dk_yaw}
              : (party_position_t){&s->x, &s->y, &s->hero_yaw};
}

static div_sim_entity_t *nearest(div_world_sim_t *s)
{
    party_position_t active = party_position(s, dk_controlled(s));
    div_sim_entity_t *best = NULL;
    double closest = 1e300;
    for (uint32_t i = 0; i < s->entity_count; ++i) {
        div_sim_entity_t *e = &s->entities[i];
        double d = dist(*active.x, *active.y, e->x, e->y);
        if (e->kind == DIV_ENT_ENEMY && e->alive && d < closest) {
            best = e;
            closest = d;
        }
    }
    return best;
}
void div_world_sim_add_item(div_world_sim_t *s,uint32_t kind,const char *name,int32_t qty,int32_t value) {
 if(!s || !name || qty<=0) return;
 for(uint32_t i=0;i<s->item_count;i++) if(s->items[i].kind==kind && !strcmp(s->items[i].name,name) && s->items[i].qty<=INT32_MAX-qty){s->items[i].qty+=qty;return;}
 if(s->item_count>=DIV_SIM_MAX_ITEMS) return;
 div_sim_item_t *it=&s->items[s->item_count]; memset(it,0,sizeof *it); it->id=++s->item_count; it->kind=kind; it->qty=qty; it->value=value; snprintf(it->name,sizeof it->name,"%s",name);
}
void div_world_sim_add_popup(div_world_sim_t *s,double x,double y,uint32_t rgb,const char *text) { if(!s || !text)return; for(unsigned i=0;i<DIV_SIM_MAX_POPUPS;i++) if(!s->popups[i].active){div_sim_popup_t *p=&s->popups[i]; *p=(div_sim_popup_t){.active=true,.x=x,.y=y,.ttl=1.5f,.rgb=rgb}; snprintf(p->text,sizeof p->text,"%s",text); return;} }
static void add_entity(div_world_sim_t *s,uint32_t kind,const char *name,double x,double y,uint32_t sprite,int hp,int atk,int xp,int gold,uint32_t npc) {
 if(s->entity_count>=DIV_SIM_MAX_ENTITIES){return;} div_sim_entity_t *e=&s->entities[s->entity_count]; *e=(div_sim_entity_t){.id=s->entity_count+1,.kind=kind,.x=x,.y=y,.home_x=x,.home_y=y,.sprite_id=sprite,.hp=hp,.max_hp=hp,.atk=atk,.xp_value=xp,.gold_value=gold,.alive=true,.npc_index=npc}; snprintf(e->name,sizeof e->name,"%s",name); s->entity_count++;
}
void div_world_sim_init(div_world_sim_t *s,bool bd,bool joined,double x,double y) {
 if(!s){return;} memset(s,0,sizeof *s); s->is_bd=bd;s->dk_joined=joined;s->x=s->spawn_x=x;s->y=s->spawn_y=y;s->dkx=x-32;s->dky=y;s->rng_state=1;
 s->hero=(div_sim_hero_t){100,100,60,60,100,1,0,200,12,10,10,11,0,120,14,5};
 div_world_sim_add_item(s,DIV_ITEM_POTION_HP,"Health Potion",3,0); div_world_sim_add_item(s,DIV_ITEM_POTION_MP,"Mana Potion",2,0); div_world_sim_add_item(s,DIV_ITEM_WEAPON,"Short Sword",1,4); s->items[2].equipped=true; div_world_sim_add_item(s,DIV_ITEM_ARMOR,"Leather Tunic",1,3); s->items[3].equipped=true; div_world_sim_add_item(s,DIV_ITEM_PYRAMID,"Teleporter Pyramid",1,0); div_world_sim_add_item(s,DIV_ITEM_MISC,"Torch",1,0); div_world_sim_add_item(s,DIV_ITEM_FOOD,"Bread",2,0); div_world_sim_add_item(s,DIV_ITEM_KEY,"Iron Key",1,0);
 if(!bd){
 add_entity(s,DIV_ENT_NPC,"Elora the Barmaid",118*64+24,302*64+48,21500,0,0,0,0,0); add_entity(s,DIV_ENT_NPC,"Elder Healer",121*64+24,303*64+16,7000,0,0,0,0,1); add_entity(s,DIV_ENT_NPC,"Aleroth Watchman",116*64+32,303*64+16,17500,0,0,0,0,2); add_entity(s,DIV_ENT_BARREL,"Powder Barrel",119*64+16,305*64+16,0,0,0,0,0,0); add_entity(s,DIV_ENT_CHEST,"Supply Chest",116*64+32,301*64+32,0,0,0,0,45,0); add_entity(s,DIV_ENT_DOOR,"Tavern Door",121*64+32,306*64,0,0,0,0,0,0); add_entity(s,DIV_ENT_ENEMY,"Orc Raider",122*64+32,308*64+32,4019,45,7,85,22,0); add_entity(s,DIV_ENT_ENEMY,"Skeleton Marauder",124*64+32,307*64+32,27500,55,9,120,30,1);
 }else if(!joined){ add_entity(s,DIV_ENT_NPC,"Bound Spirit",172*64+48,586*64+16,0,0,0,0,0,0); add_entity(s,DIV_ENT_BARREL,"Cell Barrel",168*64+40,586*64+16,0,0,0,0,0,0); add_entity(s,DIV_ENT_CHEST,"Cell Footlocker",173*64+40,588*64+16,0,0,0,0,35,0); add_entity(s,DIV_ENT_ENEMY,"Imp Jailer",174*64+16,586*64+40,0,45,7,95,20,10u);
 }else{ add_entity(s,DIV_ENT_BARREL,"Temple Barrel",x+64,y+32,0,0,0,0,0,0); add_entity(s,DIV_ENT_NPC,"Temple Watcher",x-96,y+24,0,0,0,0,0,0); add_entity(s,DIV_ENT_CHEST,"Obelisk Chest",x+128,y+64,0,0,0,0,60,0); add_entity(s,DIV_ENT_ENEMY,"Temple Skeleton",x-128,y+96,0,60,10,130,35,20u); add_entity(s,DIV_ENT_ENEMY,"Gate Guardian",x+144,y+96,0,75,12,160,45,21u); }
}
uint32_t div_world_sim_find_path(div_world_sim_t *s,div_world_scene_t *scene,double sx,double sy,double tx,double ty) {
 if(!s){return 0;} s->path_len=s->path_idx=0; if(!isfinite(sx)||!isfinite(sy)||!isfinite(tx)||!isfinite(ty)||fabs(sx)>1e12||fabs(sy)>1e12||fabs(tx)>1e12||fabs(ty)>1e12)return 0;
 if(!scene){if(!walk(s,scene,tx,ty))return 0;s->path_x[0]=tx;s->path_y[0]=ty;return s->path_len=1;}
 int64_t bx=(int64_t)floor(sx/64),by=(int64_t)floor(sy/64),gx=(int64_t)floor(tx/64)-bx+16,gy=(int64_t)floor(ty/64)-by+16; if(gx<0||gx>=33||gy<0||gy>=33)return 0;
 int g[1089],parent[1089]; bool closed[1089]={0}; for(int i=0;i<1089;i++){g[i]=INT_MAX;parent[i]=-1;} int start=16*33+16,goal=(int)gy*33+(int)gx;g[start]=0;
 for(int iter=0;iter<1089;iter++){int cur=-1,best=INT_MAX;for(int i=0;i<1089;i++)if(!closed[i]&&g[i]!=INT_MAX){int dx=abs(i%33-(int)gx),dy=abs(i/33-(int)gy);int f=g[i]+10*(dx+dy)-6*(dx<dy?dx:dy);if(f<best){best=f;cur=i;}} if(cur<0)break;if(cur==goal){int rev[1089],n=0;while(cur!=start&&cur>=0){rev[n++]=cur;cur=parent[cur];} if(n==0){if(!walk(s,scene,tx,ty))return 0;s->path_x[0]=tx;s->path_y[0]=ty;return s->path_len=1;} if(n>DIV_SIM_MAX_PATH)return 0;while(n){int v=rev[--n];s->path_x[s->path_len]=(bx+v%33-16)*64.0+32;s->path_y[s->path_len]=(by+v/33-16)*64.0+32;s->path_len++;} if(s->path_len&&walk(s,scene,tx,ty)){s->path_x[s->path_len-1]=tx;s->path_y[s->path_len-1]=ty;} return s->path_len;} closed[cur]=true; int cx=cur%33,cy=cur/33; for(int dy=-1;dy<=1;dy++)for(int dx=-1;dx<=1;dx++){int nx=cx+dx,ny=cy+dy;if((!dx&&!dy)||nx<0||nx>=33||ny<0||ny>=33)continue;int64_t wx=(bx+nx-16)*64+32,wy=(by+ny-16)*64+32;if(!walk(s,scene,(double)wx,(double)wy))continue;if(dx&&dy&&(!walk(s,scene,(double)wx,(double)((by+cy-16)*64+32))||!walk(s,scene,(double)((bx+cx-16)*64+32),(double)wy)))continue;int ni=ny*33+nx,ng=g[cur]+(dx&&dy?14:10);if(ng<g[ni]){g[ni]=ng;parent[ni]=cur;}} }
 return 0;
}
bool div_world_sim_use_item(div_world_sim_t *s,uint32_t i,char *out,size_t cap){ if(!s||i>=s->item_count)return false; div_sim_item_t *it=&s->items[i]; if(it->qty<=0)return false; if(it->kind==DIV_ITEM_PYRAMID)return div_world_sim_use_pyramid(s,out,cap); if(it->kind==DIV_ITEM_WEAPON||it->kind==DIV_ITEM_ARMOR){for(uint32_t j=0;j<s->item_count;j++)if(s->items[j].kind==it->kind)s->items[j].equipped=false;it->equipped=true;msg(out,cap,"Equipped");return true;} int32_t *v=NULL,max=0,amount=0;if(it->kind==DIV_ITEM_POTION_HP||it->kind==DIV_ITEM_FOOD){v=&s->hero.hp;max=s->hero.max_hp;amount=it->kind==DIV_ITEM_FOOD?15:50;}else if(it->kind==DIV_ITEM_POTION_MP){v=&s->hero.mp;max=s->hero.max_mp;amount=40;}if(!v||*v>=max){msg(out,cap,"Cannot use item");return false;} if(amount>max-*v)*v=max;else *v+=amount;it->qty--;msg(out,cap,"Item used");return true; }
static bool launch(div_world_sim_t *s, uint32_t kind, int damage)
{
    div_sim_proj_t *p = NULL;
    for (unsigned i = 0; i < DIV_SIM_MAX_PROJ; ++i) {
        if (!s->projs[i].active) {
            p = &s->projs[i];
            break;
        }
    }
    if (!p) return false;
    party_position_t active = party_position(s, dk_controlled(s));
    double x = *active.x, y = *active.y;
    div_sim_entity_t *e = nearest(s);
    double tx = e ? e->x : x + cos(*active.yaw) * 400;
    double ty = e ? e->y : y + sin(*active.yaw) * 400;
    double d = dist(x, y, tx, ty);
    if (d < 0.001) d = 1;
    *p = (div_sim_proj_t){
        .active = true, .kind = kind, .x = x, .y = y,
        .vx = (tx - x) / d * 400, .vy = (ty - y) / d * 400,
        .tx = tx, .ty = ty, .damage = damage, .ttl = 3, .target_id = e ? e->id : 0
    };
    return true;
}
bool div_world_sim_cast_fireball(div_world_sim_t *s,div_story_runtime_t *story,char *out,size_t cap){(void)story;if(!s||s->hero.mp<15){msg(out,cap,"Not enough mana");return false;}if(!launch(s,DIV_PROJ_FIREBALL,28)){msg(out,cap,"Too many projectiles");return false;}s->hero.mp-=15;msg(out,cap,"Fireball");return true;}
bool div_world_sim_cast_heal(div_world_sim_t *s,char *out,size_t cap){if(!s||s->hero.mp<12||s->hero.hp>=s->hero.max_hp){msg(out,cap,"Cannot heal");return false;}s->hero.mp-=12;int32_t heal=40;if(heal>s->hero.max_hp-s->hero.hp)s->hero.hp=s->hero.max_hp;else s->hero.hp+=heal;msg(out,cap,"Healed");return true;}
bool div_world_sim_use_pyramid(div_world_sim_t *s, char *out, size_t cap)
{
    if (!s) return false;
    bool has_pyramid = false;
    for (uint32_t i = 0; i < s->item_count; ++i)
        if (s->items[i].kind == DIV_ITEM_PYRAMID && s->items[i].qty > 0) { has_pyramid = true; break; }
    if (!has_pyramid) { msg(out, cap, "No pyramid"); return false; }
    bool dk_ctrl = dk_controlled(s);
    party_position_t active = party_position(s, dk_ctrl);
    if (!s->pyramid_placed) {
        s->pyramid_x = *active.x;
        s->pyramid_y = *active.y;
        s->pyramid_placed = true;
        msg(out, cap, "Pyramid placed");
        return true;
    }
    *active.x = s->pyramid_x;
    *active.y = s->pyramid_y;
    if (s->dk_joined) {
        party_position_t companion = party_position(s, !dk_ctrl);
        *companion.x = *active.x + (dk_ctrl ? 32 : -32);
        *companion.y = *active.y;
    }
    s->path_len = s->path_idx = 0;
    msg(out, cap, "Warped to pyramid");
    return true;
}

bool div_world_sim_throw_barrel(div_world_sim_t *s, char *out, size_t cap)
{
    if (!s) return false;
    party_position_t active = party_position(s, dk_controlled(s));
    div_sim_entity_t *barrel = NULL;
    double closest = 200.0;
    for (uint32_t i = 0; i < s->entity_count; ++i) {
        div_sim_entity_t *e = &s->entities[i];
        double d = dist(*active.x, *active.y, e->x, e->y);
        if (e->kind == DIV_ENT_BARREL && e->alive && d <= closest) { barrel = e; closest = d; }
    }
    if (!barrel) { msg(out, cap, "No barrel in range"); return false; }
    if (!launch(s, DIV_PROJ_BARREL, 32)) { msg(out, cap, "Cannot throw barrel"); return false; }
    barrel->alive = false;
    msg(out, cap, "Barrel thrown");
    return true;
}
bool div_world_sim_interact_entity(div_world_sim_t *s,div_story_runtime_t *story,uint32_t id,bool *dialog,uint32_t *npc,char *out,size_t cap){(void)story;if(dialog)*dialog=false;if(npc)*npc=0;if(!s)return false;div_sim_entity_t *e=entity(s,id);if(!e)return false;switch(e->kind){case DIV_ENT_NPC:if(dialog)*dialog=true;if(npc)*npc=e->npc_index;msg(out,cap,"Talk");return true;case DIV_ENT_DOOR:e->open=!e->open;msg(out,cap,e->open?"Door opened":"Door closed");return true;case DIV_ENT_CHEST:if(e->looted)return false;e->open=e->looted=true;s->hero.gold+=e->gold_value;div_world_sim_add_item(s,DIV_ITEM_POTION_HP,"Health Potion",1,0);msg(out,cap,"Chest opened");return true;case DIV_ENT_LOOT:if(e->looted)return false;e->looted=true;msg(out,cap,"Loot collected");return true;default:return false;}}
bool div_world_sim_allocate_stat(div_world_sim_t *s,uint32_t i){if(!s||s->hero.stat_points<=0||i>3)return false;if(i==0){++s->hero.str;s->hero.atk+=2;}else if(i==1){++s->hero.agi;s->hero.def+=1;}else if(i==2){++s->hero.intel;s->hero.max_mp+=8;s->hero.mp+=8;}else{++s->hero.con;s->hero.max_hp+=12;s->hero.hp+=12;}--s->hero.stat_points;return true;}
void div_world_sim_queue_cmd(div_world_sim_t *s,uint32_t cmd,uint32_t id,double x,double y){
 if(!s)return;
 if(cmd==DIV_CMD_NONE){s->cmd_queue_len=0;s->queued_cmd=DIV_CMD_NONE;return;}
 if(s->cmd_queue_len>=DIV_SIM_MAX_CMD_QUEUE)return;
 s->cmd_queue[s->cmd_queue_len++]=(div_sim_cmd_t){cmd,id,x,y};
 s->queued_cmd=s->cmd_queue[0].cmd;s->queued_entity_id=s->cmd_queue[0].entity_id;
 s->queued_x=s->cmd_queue[0].x;s->queued_y=s->cmd_queue[0].y;
}
void div_world_sim_apply_enemy_damage(div_world_sim_t *s,div_story_runtime_t *story,div_sim_entity_t *e,int32_t dmg){if(!s||!e||e->kind!=DIV_ENT_ENEMY||!e->alive||dmg<=0)return;char buf[32];snprintf(buf,sizeof buf,"-%d",dmg);div_world_sim_add_popup(s,e->x,e->y,0xff5555,buf);e->hp=dmg>=e->hp?0:e->hp-dmg;if(e->hp)return;e->alive=false;s->kills++;s->hero.xp+=e->xp_value;s->hero.gold+=e->gold_value;add_entity(s,DIV_ENT_LOOT,"Loot Bag",e->x,e->y,0,0,0,0,0,0);while(s->hero.xp>=s->hero.xp_next&&s->hero.xp_next>0){s->hero.xp-=s->hero.xp_next;s->hero.xp_next+=100;s->hero.level++;s->hero.max_hp+=20;s->hero.max_mp+=10;s->hero.stat_points+=2;s->hero.atk+=2;}if(story)div_story_runtime_on_enemy_killed(story,e->npc_index);}
static bool walk(div_world_sim_t *s,div_world_scene_t *scene,double x,double y){for(uint32_t i=0;i<s->entity_count;i++){div_sim_entity_t *e=&s->entities[i];if(e->kind==DIV_ENT_DOOR&&!e->open&&dist(x,y,e->x,e->y)<28.0)return false;}return !scene||div_world_scene_is_walkable(scene,(int64_t)x,(int64_t)y,s->is_bd);}
void div_world_sim_tick(div_world_sim_t *s,div_world_scene_t *scene,div_story_runtime_t *story,float dt,double dx,double dy,bool *foot,bool *hit){
 if(foot){*foot=false;}if(hit){*hit=false;}if(!s||!isfinite(dt)||dt<=0)return;
 for(unsigned i=0;i<DIV_SIM_MAX_POPUPS;i++)if(s->popups[i].active){s->popups[i].ttl-=dt;s->popups[i].y-=20*dt;if(s->popups[i].ttl<=0)s->popups[i].active=false;}
 if(s->paused)return;
 bool dk_ctrl = dk_controlled(s);
 party_position_t active = party_position(s, dk_ctrl);
 double *ax = active.x, *ay = active.y;
 div_sim_cmd_t queue[DIV_SIM_MAX_CMD_QUEUE];
 uint32_t count = s->cmd_queue_len;
 memcpy(queue, s->cmd_queue, count * sizeof queue[0]);
 s->cmd_queue_len = 0; s->queued_cmd = DIV_CMD_NONE;
 for (uint32_t q = 0; q < count; ++q) {
 div_sim_cmd_t command = queue[q];
 uint32_t cmd = command.cmd;
 if (cmd == DIV_CMD_MOVE) {
     div_world_sim_find_path(s, scene, *ax, *ay, command.x, command.y);
 } else if (cmd == DIV_CMD_ATTACK) {
     s->target_entity_id = command.entity_id;
     s->path_len = s->path_idx = 0;
     div_sim_entity_t *queued_target = entity(s, s->target_entity_id);
     if (queued_target && queued_target->alive && queued_target->kind == DIV_ENT_ENEMY) {
         (void)div_world_sim_find_path(s, scene, *ax, *ay, queued_target->x, queued_target->y);
     }
 } else if (cmd == DIV_CMD_FIREBALL) (void)div_world_sim_cast_fireball(s, story, NULL, 0);
 else if (cmd == DIV_CMD_BARREL) (void)div_world_sim_throw_barrel(s, NULL, 0);
 else if (cmd == DIV_CMD_HEAL) (void)div_world_sim_cast_heal(s, NULL, 0);
 else if (cmd == DIV_CMD_PYRAMID) (void)div_world_sim_use_pyramid(s, NULL, 0);
 else if (cmd == DIV_CMD_USE_ITEM) (void)div_world_sim_use_item(s, command.entity_id, NULL, 0);
 else if (cmd == DIV_CMD_INTERACT) { bool dlg = false; uint32_t npc = 0; if (div_world_sim_interact_entity(s, story, command.entity_id, &dlg, &npc, NULL, 0) && dlg) { s->pending_dialog = true; s->pending_dialog_npc = npc; } }
 else if (cmd == DIV_CMD_LOOT_ALL) {
     for (uint32_t i = 0; i < s->entity_count; ++i) {
         div_sim_entity_t *e = &s->entities[i];
         if ((e->kind == DIV_ENT_LOOT || e->kind == DIV_ENT_CHEST) && !e->looted && dist(*ax, *ay, e->x, e->y) <= 200.0)
             (void)div_world_sim_interact_entity(s, story, e->id, NULL, NULL, NULL, 0);
     }
 }

 }
 s->attack_cd -= dt;
 s->anim_time += dt;
 double length = hypot(dx, dy), step = 150 * dt;
 if (!isfinite(length)) length = 0;
 if (length > 0) {
     dx /= length;
     dy /= length;
     s->path_len = s->path_idx = 0;
 } else if (s->path_idx < s->path_len) {
     dx = s->path_x[s->path_idx] - *ax;
     dy = s->path_y[s->path_idx] - *ay;
     length = hypot(dx, dy);
     if (length <= step) {
         step = length;
         ++s->path_idx;
     }
     if (length > 0) {
         dx /= length;
         dy /= length;
     }
 }
 if (length > 0) {
     double nx = *ax + dx * step, ny = *ay + dy * step;
     if (walk(s, scene, nx, ny)) {
         *ax = nx;
         *ay = ny;
     }
     *active.yaw = (float)atan2(dy, dx);
     s->footstep_timer -= dt;
     if (s->footstep_timer <= 0) {
         if (foot) *foot = true;
         s->footstep_timer = 0.35f;
     }
 }
 if (s->dk_joined) {
     party_position_t companion = party_position(s, !dk_ctrl);
     double d = dist(*companion.x, *companion.y, *ax, *ay);
     if (d > 48) {
         double n = fmin(130 * dt, d - 48);
         double vx = (*ax - *companion.x) / d, vy = (*ay - *companion.y) / d;
         double nx = *companion.x + vx * n, ny = *companion.y + vy * n;
         if (walk(s, scene, nx, ny)) {
             *companion.x = nx;
             *companion.y = ny;
         }
         *companion.yaw = (float)atan2(vy, vx);
     }
 }
 div_sim_entity_t *target = entity(s, s->target_entity_id);
 if (target && target->alive && target->kind == DIV_ENT_ENEMY &&
     dist(*ax, *ay, target->x, target->y) < 84 && s->attack_cd <= 0) {
     div_world_sim_apply_enemy_damage(s, story, target, s->hero.atk);
     s->attack_cd = 0.55f;
     if (hit) *hit = true;
 }
 for(unsigned i=0;i<DIV_SIM_MAX_PROJ;i++){div_sim_proj_t *p=&s->projs[i];if(!p->active)continue;double ox=p->x,oy=p->y;p->x+=p->vx*dt;p->y+=p->vy*dt;p->ttl-=dt;div_sim_entity_t *e=entity(s,p->target_id);if(e&&e->alive){double vx=p->x-ox,vy=p->y-oy,den=vx*vx+vy*vy,t=den>0?((e->x-ox)*vx+(e->y-oy)*vy)/den:0;t=fmax(0,fmin(1,t));if(dist(ox+vx*t,oy+vy*t,e->x,e->y)<36){div_world_sim_apply_enemy_damage(s,story,e,p->damage);p->active=false;if(hit)*hit=true;}}if(p->ttl<=0)p->active=false;}
 for (uint32_t i = 0; i < s->entity_count; ++i) {
     div_sim_entity_t *e = &s->entities[i];
     if (e->kind != DIV_ENT_ENEMY || !e->alive) continue;
     double d = dist(*ax, *ay, e->x, e->y);
     if (d < 260) e->aggro = true;
     if (!e->aggro) continue;
     e->attack_cd -= dt;
     if (d < 76 && e->attack_cd <= 0) {
         int damage = e->atk - s->hero.def / 2;
         if (damage < 1) damage = 1;
         s->hero.hp -= damage;
         e->attack_cd = 1;
         if (s->is_bd && s->dk_joined) {
             uint32_t lethal = 0, hp = 0;
             (void)div_ada_campaign_soulforge_damage(0, (uint32_t)damage, &lethal, &hp);
         }
         if (s->hero.hp <= 0) {
             s->hero.hp = s->hero.max_hp * 3 / 5;
             s->x = s->spawn_x;
             s->y = s->spawn_y;
             s->dkx = s->spawn_x - 32;
             s->dky = s->spawn_y;
             s->path_len = s->path_idx = 0;
         }
     } else if (d >= 76) {
         double n = fmin(70 * dt, d - 75);
         double nx = e->x + (*ax - e->x) / d * n, ny = e->y + (*ay - e->y) / d * n;
         if (walk(s, scene, nx, ny)) {
             e->x = nx;
             e->y = ny;
         }
     }
 }
 float goal = scene && !s->is_bd &&
              !div_world_scene_is_indoor_tile(scene, (int64_t)*ax, (int64_t)*ay) ? 1.0f : 0.0f;
 float rate = 3 * dt;
 if (s->roof_alpha < goal) s->roof_alpha = fminf(goal, s->roof_alpha + rate);
 else s->roof_alpha = fmaxf(goal, s->roof_alpha - rate);
}
typedef struct {
    div_world_sim_t sim;
    uint32_t osiris_rules_executed, osiris_goals_completed;
    uint32_t quest_count;
    uint32_t quest_ids[DIV_STORY_MAX_QUESTS];
    uint8_t quest_states[DIV_STORY_MAX_QUESTS];
} save_payload_t;
#define ADA_MAX (1024u*1024u)
static void put32(uint8_t *p,uint32_t n){p[0]=(uint8_t)n;p[1]=(uint8_t)(n>>8);p[2]=(uint8_t)(n>>16);p[3]=(uint8_t)(n>>24);}
static uint32_t get32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
div_status_t div_world_sim_save_file(const div_world_sim_t *s, const div_story_runtime_t *story,
                                     const char *path)
{
    if (!s || !path || (story && story->quest_count > DIV_STORY_MAX_QUESTS)) return DIV_ERR_INVALID;
#ifdef _WIN32
    char dir[MAX_PATH] = ".";
    const char *separator = strrchr(path, '/');
    const char *backslash = strrchr(path, '\\');
    if (backslash && (!separator || backslash > separator)) separator = backslash;
    if (separator) {
        size_t dir_len = (size_t)(separator - path) + 1;
        if (dir_len >= sizeof dir) return DIV_ERR_INVALID;
        memcpy(dir, path, dir_len);
        dir[dir_len] = '\0';
    }
#else
    size_t path_len = strlen(path);
    if (path_len > SIZE_MAX - 12) return DIV_ERR_INVALID;
#endif
    save_payload_t p = {0};
    p.sim = *s;
    p.sim.saves_done = s->saves_done + 1u;
    if (story) {
        p.osiris_rules_executed = story->osiris_rules_executed;
        p.osiris_goals_completed = story->osiris_goals_completed;
        p.quest_count = story->quest_count;
        for (uint32_t i = 0; i < p.quest_count; ++i) {
            p.quest_ids[i] = story->quests[i].id;
            p.quest_states[i] = story->quests[i].state;
        }
    }

    uint8_t *ada = malloc(ADA_MAX);
    if (!ada) return DIV_ERR_INTERNAL;
    size_t len = 0;
    if (story && div_ada_serialize_snapshot(ada, ADA_MAX, &len) != DIV_OK) {
        free(ada);
        return DIV_ERR_INTERNAL;
    }
    if (len > ADA_MAX) {
        free(ada);
        return DIV_ERR_INVALID;
    }
    uint8_t header[52] = {0};
    memcpy(header, "DIVS1\0\0\0", 8);
    put32(header + 8, 1);
    put32(header + 12, (uint32_t)sizeof p);
    put32(header + 16, (uint32_t)len);
    div_sha256_ctx_t ctx;
    div_sha256_t hash;
    div_sha256_init(&ctx);
    div_sha256_update(&ctx, (const uint8_t *)&p, sizeof p);
    div_sha256_update(&ctx, ada, len);
    div_sha256_final(&ctx, &hash);
    memcpy(header + 20, hash.bytes, 32);

#ifdef _WIN32
    char *tmp_path = malloc(MAX_PATH);
#else
    char *tmp_path = malloc(path_len + 12);
#endif
    if (!tmp_path) {
        free(ada);
        return DIV_ERR_INTERNAL;
    }
    bool ok = false;
#ifdef _WIN32
    if (!GetTempFileNameA(dir, "div", 0, tmp_path)) goto done;
    FILE *f = fopen(tmp_path, "wb");
#else
    memcpy(tmp_path, path, path_len);
    memcpy(tmp_path + path_len, ".tmp.XXXXXX", 12);
    int fd = mkstemp(tmp_path);
    if (fd < 0) goto done;
    FILE *f = fdopen(fd, "wb");
    if (!f) close(fd);
#endif
    if (f) {
        ok = fwrite(header, 1, sizeof header, f) == sizeof header &&
             fwrite(&p, 1, sizeof p, f) == sizeof p &&
             fwrite(ada, 1, len, f) == len &&
             fflush(f) == 0;
#ifdef _WIN32
        if (ok) ok = _commit(_fileno(f)) == 0;
#else
        if (ok) ok = fsync(fileno(f)) == 0;
#endif
        if (fclose(f) != 0) ok = false;
    }
    if (ok) {
#ifdef _WIN32
        ok = MoveFileExA(tmp_path, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
        ok = rename(tmp_path, path) == 0;
#endif
    }
    if (!ok) remove(tmp_path);
done:
    free(tmp_path);
    free(ada);
    return ok ? DIV_OK : DIV_ERR_INVALID;
}
static bool valid_coord(double v) { return isfinite(v) && fabs(v) <= 1e7; }
static bool valid_f32(float v) { return isfinite(v) && fabsf(v) <= 1e7f; }
div_status_t div_world_sim_load_file(div_world_sim_t *s, div_story_runtime_t *story,
                                     const char *path)
{
    if (!s || !path) return DIV_ERR_INVALID;
    FILE *f = fopen(path, "rb");
    if (!f) return DIV_ERR_INVALID;

    uint8_t h[52];
    save_payload_t p;
    uint8_t *ada = NULL;
    div_status_t status = DIV_ERR_INVALID;
    if (fread(h, 1, sizeof h, f) != sizeof h || memcmp(h, "DIVS1\0\0\0", 8) ||
        get32(h + 8) != 1 || get32(h + 12) != sizeof p || get32(h + 16) > ADA_MAX)
        goto done;
    uint32_t len = get32(h + 16);
    ada = malloc(len ? len : 1);
    if (!ada) {
        status = DIV_ERR_INTERNAL;
        goto done;
    }
    if (fread(&p, 1, sizeof p, f) != sizeof p || fread(ada, 1, len, f) != len ||
        fgetc(f) != EOF || ferror(f))
        goto done;
    div_sha256_ctx_t ctx;
    div_sha256_t hash;
    div_sha256_init(&ctx);
    div_sha256_update(&ctx, (const uint8_t *)&p, sizeof p);
    div_sha256_update(&ctx, ada, len);
    div_sha256_final(&ctx, &hash);
    if (memcmp(hash.bytes, h + 20, 32)) {
        status = DIV_ERR_CHECKSUM;
        goto done;
    }
    if (p.sim.is_bd != s->is_bd) goto done;
    if (p.sim.item_count > DIV_SIM_MAX_ITEMS || p.sim.entity_count > DIV_SIM_MAX_ENTITIES ||
        p.sim.cmd_queue_len > DIV_SIM_MAX_CMD_QUEUE || p.sim.path_len > DIV_SIM_MAX_PATH || p.sim.path_idx > p.sim.path_len ||
        p.quest_count > DIV_STORY_MAX_QUESTS ||
        (story && (story->quest_count > DIV_STORY_MAX_QUESTS || p.quest_count > story->quest_count)) ||
        (!story && len))
        goto done;
    for (uint32_t i = 0; i < p.quest_count; ++i)
        if (p.quest_states[i] > DIV_QUEST_COMPLETED) goto done;
    for (uint32_t i = 0; i < p.sim.item_count; ++i)
        if (!memchr(p.sim.items[i].name, '\0', sizeof p.sim.items[i].name)) goto done;
    for (uint32_t i = 0; i < p.sim.entity_count; ++i)
        if (!memchr(p.sim.entities[i].name, '\0', sizeof p.sim.entities[i].name)) goto done;
    for (uint32_t i = 0; i < DIV_SIM_MAX_POPUPS; ++i)
        if (!memchr(p.sim.popups[i].text, '\0', sizeof p.sim.popups[i].text)) goto done;
    if (!valid_coord(p.sim.x) || !valid_coord(p.sim.y) || !valid_coord(p.sim.dkx) ||
        !valid_coord(p.sim.dky) || !valid_coord(p.sim.spawn_x) || !valid_coord(p.sim.spawn_y) ||
        !valid_coord(p.sim.pyramid_x) || !valid_coord(p.sim.pyramid_y) ||
        !valid_coord(p.sim.queued_x) || !valid_coord(p.sim.queued_y) ||
        !valid_f32(p.sim.hero_yaw) || !valid_f32(p.sim.dk_yaw) || !valid_f32(p.sim.anim_time) ||
        !valid_f32(p.sim.attack_cd) || !valid_f32(p.sim.footstep_timer) ||
        !isfinite(p.sim.roof_alpha) || p.sim.roof_alpha < 0.0f || p.sim.roof_alpha > 1.0f ||
        p.sim.party_active > 1u || (!p.sim.dk_joined && p.sim.party_active != 0u) ||
        p.sim.hero.hp < 0 || p.sim.hero.mp < 0 || p.sim.hero.xp < 0 ||
        p.sim.hero.level < 1 || p.sim.hero.stat_points < 0 || p.sim.hero.max_hp <= 0 ||
        p.sim.hero.max_mp <= 0 || p.sim.hero.xp_next <= 0 ||
        p.sim.hero.max_hp > 1000000 || p.sim.hero.max_mp > 1000000 ||
        p.sim.hero.hp > p.sim.hero.max_hp || p.sim.hero.mp > p.sim.hero.max_mp ||
        p.sim.hero.xp > 100000000 || p.sim.hero.xp_next > 100000000 ||
        p.sim.hero.gold < 0 || p.sim.hero.gold > 100000000 ||
        p.sim.hero.atk < 0 || p.sim.hero.atk > 100000 ||
        p.sim.hero.def < 0 || p.sim.hero.def > 100000) goto done;
    for (uint32_t i = 0; i < p.sim.cmd_queue_len; ++i)
        if (!valid_coord(p.sim.cmd_queue[i].x) || !valid_coord(p.sim.cmd_queue[i].y)) goto done;
    for (uint32_t i = 0; i < p.sim.path_len; ++i)
        if (!valid_coord(p.sim.path_x[i]) || !valid_coord(p.sim.path_y[i])) goto done;
    for (uint32_t i = 0; i < p.sim.entity_count; ++i) {
        const div_sim_entity_t *e = &p.sim.entities[i];
        if (!valid_coord(e->x) || !valid_coord(e->y) || !valid_coord(e->home_x) ||
            !valid_coord(e->home_y) || !valid_f32(e->attack_cd)) goto done;
    }
    for (uint32_t i = 0; i < DIV_SIM_MAX_PROJ; ++i) {
        const div_sim_proj_t *v = &p.sim.projs[i];
        if (v->active && (!valid_coord(v->x) || !valid_coord(v->y) || !valid_coord(v->vx) ||
            !valid_coord(v->vy) || !valid_coord(v->tx) || !valid_coord(v->ty) || !valid_f32(v->ttl))) goto done;
    }
    for (uint32_t i = 0; i < DIV_SIM_MAX_POPUPS; ++i) {
        const div_sim_popup_t *v = &p.sim.popups[i];
        if (v->active && (!valid_coord(v->x) || !valid_coord(v->y) || !valid_f32(v->ttl))) goto done;
    }
    if (len && div_ada_restore_snapshot(ada, len) != DIV_OK) goto done;
    *s = p.sim;
    if (story) {
        story->osiris_rules_executed = p.osiris_rules_executed;
        story->osiris_goals_completed = 0;
        for (uint32_t g = 1; g <= 4; ++g) {
            uint32_t state = 0;
            if (div_ada_osiris_goal_state(g, &state) == DIV_OK && state == DIV_OSIRIS_GOAL_COMPLETED) ++story->osiris_goals_completed;
        }
        for (uint32_t i = 0; i < p.quest_count; ++i) {
            for (uint32_t j = 0; j < story->quest_count; ++j) {
                if (story->quests[j].id == p.quest_ids[i]) {
                    story->quests[j].state = p.quest_states[i];
                    break;
                }
            }
        }
    }
    status = DIV_OK;
done:
    free(ada);
    fclose(f);
    return status;
}
