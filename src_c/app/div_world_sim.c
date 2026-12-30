/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE 1
#endif
#include <unistd.h>
#include <sys/stat.h>
#else
#define WIN32_LEAN_AND_MEAN
#include <io.h>
#include <sys/stat.h>
#include <windows.h>
#endif

#include "div_world_sim.h"
#include <assert.h>
#include <ctype.h>
#include <fcntl.h>
#include <float.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>

static uint32_t loot_random(div_world_sim_t *s) {
 s->rng_state = s->rng_state * 1664525u + 1013904223u;
 return s->rng_state;
}
void div_world_sim_set_loot_tables(div_world_sim_t *s, const div_treasure_table_t *tr, const div_itemgen_table_t *ig) {
 if (s) { s->loot_treasure=tr; s->loot_itemgen=ig; }
}
bool div_world_sim_generate_loot(div_world_sim_t *s, const div_treasure_table_t *tr, const div_itemgen_table_t *ig, int32_t level, char *out_name, size_t cap, uint32_t *out_kind, int32_t *out_val, int32_t *out_power, uint8_t *out_slot) {
 if (!s || !out_name || !cap || !out_kind || !out_val || !out_power || !out_slot) return false;
 const div_treasure_item_t *item=NULL;
 const div_itemgen_entry_t *gen=NULL;
 if (tr && tr->items && tr->count) item=&tr->items[loot_random(s)%tr->count];
 if (ig && ig->entries && ig->count) {
  uint32_t eligible=0;
  for (uint32_t i=0;i<ig->count;++i) if (ig->entries[i].min_level<=level && ig->entries[i].stat_name[0]) ++eligible;
  if (eligible) { uint32_t pick=loot_random(s)%eligible; for (uint32_t i=0;i<ig->count;++i) if (ig->entries[i].min_level<=level && ig->entries[i].stat_name[0] && pick--==0u) { gen=&ig->entries[i]; break; } }
 }
 if (!item && !gen) return false;
 if (item) snprintf(out_name,cap,"%.*s",(int)sizeof item->name,item->name);
 else snprintf(out_name,cap,"%.*s",(int)sizeof gen->stat_name,gen->stat_name);
 *out_kind=item ? item->kind : (gen->slot_mask&1u ? DIV_ITEM_WEAPON : gen->slot_mask&14u ? DIV_ITEM_ARMOR : DIV_ITEM_MISC);
 if (*out_kind<DIV_ITEM_POTION_HP || *out_kind>DIV_ITEM_MISC) *out_kind=DIV_ITEM_MISC;
 *out_slot=*out_kind==DIV_ITEM_WEAPON ? 0u : *out_kind==DIV_ITEM_ARMOR ? 1u : 0u;
 *out_val=gen && gen->gold>0 ? gen->gold : 0;
 *out_power=0;
 if (gen && gen->max_val>=gen->min_val) { uint64_t span=(uint64_t)((int64_t)gen->max_val-gen->min_val)+1u; int64_t value=(int64_t)gen->min_val+loot_random(s)%span; *out_power=value<0?0:value>100000?100000:(int32_t)value; }
 return true;
}

static void msg(char *out, size_t cap, const char *s) { if (out && cap) snprintf(out, cap, "%s", s); }
void div_world_sim_log(div_world_sim_t *s, const char *text) {
 if (!s || !text) return;
 snprintf(s->combat_log[s->combat_log_head], sizeof s->combat_log[0], "%s", text);
 s->combat_log_head = (s->combat_log_head + 1u) % DIV_SIM_MAX_LOG;
 if (s->combat_log_count < DIV_SIM_MAX_LOG) ++s->combat_log_count;
}
void div_world_sim_set_skill_names(div_world_sim_t *s, const char *const *names, uint32_t count) {
 if (!s) return;
 memset(s->retail_skill_names, 0, sizeof s->retail_skill_names);
 if (!names) return;
 if (count > DIV_SIM_MAX_SKILLS) count = DIV_SIM_MAX_SKILLS;
 for (uint32_t i=0; i<count; ++i) if (names[i]) snprintf(s->retail_skill_names[i], sizeof s->retail_skill_names[i], "%s", names[i]);
}
void div_world_sim_set_dk_stance(div_world_sim_t *s, uint8_t stance) {
 if (s && stance <= DIV_DK_STANCE_PASSIVE) s->dk_stance = stance;
}
static bool valid_bool_byte(const bool *p) {
    unsigned char b = 0;
    memcpy(&b, p, 1);
    return b <= 1u;
}
static bool valid_v6_item(const div_sim_item_t *it) {
    return valid_bool_byte(&it->equipped) && memchr(it->name, '\0', sizeof it->name) &&
        it->slot < 10u && it->weight >= 0 && it->qty >= 0 && it->value >= 0 &&
        it->power >= -100000 && it->power <= 100000 && it->durability >= 0 &&
        it->max_durability >= 0 && it->durability <= it->max_durability &&
        it->charm_bonus <= 20u && (!it->equipped || (it->qty > 0 &&
        (it->kind == DIV_ITEM_WEAPON || it->kind == DIV_ITEM_ARMOR)));
}
static bool valid_v6_inventory(const div_world_sim_t *s) {
    if (s->item_count > DIV_SIM_MAX_ITEMS || s->extra_item_count > DIV_SIM_EXTRA_ITEMS ||
        (s->extra_item_count && s->item_count != DIV_SIM_MAX_ITEMS)) return false;
    uint32_t equipped_mask = 0u;
    for (uint32_t group = 0; group < 2u; ++group) {
        uint32_t count = group ? s->extra_item_count : s->item_count;
        for (uint32_t i = 0; i < count; ++i) {
            const div_sim_item_t *it = group ? &s->extra_items[i] : &s->items[i];
            if (!valid_v6_item(it)) return false;
            if (it->equipped) {
                if (equipped_mask & (1u << it->slot)) return false;
                equipped_mask |= 1u << it->slot;
            }
        }
    }
    return true;
}
static double dist(double x, double y, double a, double b) { return hypot(x-a,y-b); }
static bool walk(div_world_sim_t *s, div_world_scene_t *scene, double x, double y);
static bool pull_lever(div_world_sim_t *s, div_sim_entity_t *lever, char *out, size_t cap) {
 div_sim_entity_t *door = NULL;
 double closest = 320.0;
 for (uint32_t i = 0; i < s->entity_count; ++i) {
  div_sim_entity_t *candidate = &s->entities[i];
  if (candidate->kind != DIV_ENT_DOOR || !candidate->alive) continue;
  double d = dist(lever->x, lever->y, candidate->x, candidate->y);
  if (d <= closest && (!door || d < closest)) {
   closest = d;
   door = candidate;
  }
 }
 lever->open = !lever->open;
 if (door) {
  door->open = lever->open;
  door->lock_level = 0u;
 }
 div_world_sim_spawn_fx(s, DIV_FX_SPARK, lever->x, lever->y, 0xffe060u, 0.5f);
 msg(out, cap, door ? (door->open ? "Lever pulled: door opened" : "Lever reset: door closed") : "Lever pulled");
 return true;
}
static bool record_instance_state(div_world_sim_t *s, uint32_t map, const div_sim_entity_t *e);
static void drop_entity_refs(div_world_sim_t *s, uint32_t id);
static div_sim_entity_t *entity(div_world_sim_t *s, uint32_t id) { for(uint32_t i=0;i<s->entity_count;i++) if(s->entities[i].id==id) return &s->entities[i]; return NULL; }
typedef struct {
    double *x, *y;
    float *yaw;
} party_position_t;

static bool dk_controlled(const div_world_sim_t *s)
{
    return s && s->dk_joined && s->party_active == 1u;
}

static party_position_t party_position(div_world_sim_t *s, bool dk)
{
    return dk ? (party_position_t){&s->dkx, &s->dky, &s->dk_yaw}
              : (party_position_t){&s->x, &s->y, &s->hero_yaw};
}

static div_sim_entity_t *nearest_for(div_world_sim_t *s, bool dk)
{
    party_position_t active = party_position(s, dk);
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
static div_sim_entity_t *nearest(div_world_sim_t *s) { return nearest_for(s, dk_controlled(s)); }
static uint32_t hero_total_items(const div_world_sim_t *s) {
 if(!s) return 0u;
 uint32_t base = s->item_count < DIV_SIM_MAX_ITEMS ? s->item_count : DIV_SIM_MAX_ITEMS;
 uint32_t ex = s->item_count == DIV_SIM_MAX_ITEMS ? s->extra_item_count : 0u;
 if(ex > DIV_SIM_EXTRA_ITEMS) ex = DIV_SIM_EXTRA_ITEMS;
 return base + ex;
}
static const div_sim_item_t *hero_item_at_const(const div_world_sim_t *s, uint32_t idx) {
 if(!s) return NULL;
 if(idx < s->item_count && idx < DIV_SIM_MAX_ITEMS) return &s->items[idx];
 if(s->item_count != DIV_SIM_MAX_ITEMS || idx < DIV_SIM_MAX_ITEMS) return NULL;
 uint32_t e = idx - DIV_SIM_MAX_ITEMS;
 return e < s->extra_item_count && e < DIV_SIM_EXTRA_ITEMS ? &s->extra_items[e] : NULL;
}
static bool party_has_item_kind(const div_world_sim_t *s, uint32_t kind) {
 if(!s) return false;
 for(uint32_t i=0;i<hero_total_items(s);i++) {
  const div_sim_item_t *it=hero_item_at_const(s,i);
  if(it && it->kind==kind && it->qty>0) return true;
 }
 if(s->dk_joined) for(uint32_t i=0;i<s->dk_item_count && i<DIV_SIM_MAX_ITEMS;i++)
  if(s->dk_items[i].kind==kind && s->dk_items[i].qty>0) return true;
 return false;
}
static div_sim_item_t *hero_item_at(div_world_sim_t *s, uint32_t idx) {
 if(!s) return NULL;
 if(idx < s->item_count && idx < DIV_SIM_MAX_ITEMS) return &s->items[idx];
 if(s->item_count != DIV_SIM_MAX_ITEMS || idx < DIV_SIM_MAX_ITEMS) return NULL;
 uint32_t e = idx - DIV_SIM_MAX_ITEMS;
 return e < s->extra_item_count && e < DIV_SIM_EXTRA_ITEMS ? &s->extra_items[e] : NULL;
}
uint32_t div_world_sim_total_items(const div_world_sim_t *s) {
 if(!s) return 0u;
 if(dk_controlled(s)) return s->dk_item_count < DIV_SIM_MAX_ITEMS ? s->dk_item_count : DIV_SIM_MAX_ITEMS;
 return hero_total_items(s);
}
const div_sim_item_t *div_world_sim_item_at_const(const div_world_sim_t *s, uint32_t idx) {
 if(!s) return NULL;
 if(dk_controlled(s)) return idx < s->dk_item_count && idx < DIV_SIM_MAX_ITEMS ? &s->dk_items[idx] : NULL;
 return hero_item_at_const(s, idx);
}
div_sim_item_t *div_world_sim_item_at(div_world_sim_t *s, uint32_t idx) {
 if(!s) return NULL;
 if(dk_controlled(s)) return idx < s->dk_item_count && idx < DIV_SIM_MAX_ITEMS ? &s->dk_items[idx] : NULL;
 return hero_item_at(s, idx);
}
void drop_queued_item_slot(div_world_sim_t *s, bool dk, uint32_t slot)
{
    uint32_t kept = 0u;
    for (uint32_t q = 0u; q < s->cmd_queue_len && q < DIV_SIM_MAX_CMD_QUEUE; ++q) {
        if (s->cmd_queue[q].cmd == DIV_CMD_USE_ITEM &&
            (dk_controlled(s) && !(s->cmd_queue[q].x >= 1.5)) == dk &&
            s->cmd_queue[q].entity_id == slot) continue;
        s->cmd_queue[kept++] = s->cmd_queue[q];
    }
    s->cmd_queue_len = kept;
    s->queued_cmd = kept ? s->cmd_queue[0].cmd : DIV_CMD_NONE;
    s->queued_entity_id = kept ? s->cmd_queue[0].entity_id : 0u;
    s->queued_x = kept ? s->cmd_queue[0].x : 0.0;
    s->queued_y = kept ? s->cmd_queue[0].y : 0.0;
}
bool div_world_sim_pop_killed_event(div_world_sim_t *s, div_sim_killed_ev_t *out) {
 if (!s || !out || !s->killed_queue_len) return false;
 *out = s->killed_queue[0];
 --s->killed_queue_len;
 memmove(s->killed_queue, s->killed_queue + 1, s->killed_queue_len * sizeof s->killed_queue[0]);
 return true;
}
bool div_world_sim_pop_item_event(div_world_sim_t *s, div_sim_item_ev_t *out) {
 if (!s || !out || !s->item_queue_len) return false;
 *out = s->item_queue[0];
 --s->item_queue_len;
 memmove(s->item_queue, s->item_queue + 1, s->item_queue_len * sizeof s->item_queue[0]);
 return true;
}
static void push_item_event(div_world_sim_t *s, const div_sim_item_t *item, int32_t qty) {
 if (s->item_queue_len >= DIV_SIM_MAX_ITEM_QUEUE) return;
 div_sim_item_ev_t *ev = &s->item_queue[s->item_queue_len++];
 ev->kind = item->kind;
 ev->qty = qty;
 memcpy(ev->name, item->name, sizeof ev->name);
}
static bool add_item_ex_for(div_world_sim_t *s,uint32_t kind,const char *name,int32_t qty,int32_t value,uint8_t slot,int32_t power,int32_t max_dur,int32_t weight,bool dk,bool dry_run) {
 if(!s || !name || qty<=0) return false;
 if(dk) {
  if(max_dur<=0 && kind!=DIV_ITEM_WEAPON && kind!=DIV_ITEM_ARMOR) for(uint32_t i=0;i<s->dk_item_count && i<DIV_SIM_MAX_ITEMS;i++) {
   div_sim_item_t *candidate=&s->dk_items[i];
   if(candidate->qty>0 && !candidate->equipped && candidate->kind==kind && candidate->value==value && candidate->power==power && candidate->slot==slot && candidate->max_durability==max_dur && candidate->weight==weight && !strcmp(candidate->name,name)) {
    if(candidate->qty>INT32_MAX-qty) continue;
    if(!dry_run) { candidate->qty+=qty; push_item_event(s,candidate,qty); }
    return true;
   }
  }
  div_sim_item_t *item=NULL; uint32_t id=0u;
  for(uint32_t i=0;i<s->dk_item_count && i<DIV_SIM_MAX_ITEMS;i++) {
   div_sim_item_t *candidate=&s->dk_items[i];
   if(!candidate->equipped && candidate->qty<=0) { if(!dry_run) drop_queued_item_slot(s,dk,i); item=candidate; id=item->id?item->id:i+1u; break; }
  }
  if(!item && s->dk_item_count<DIV_SIM_MAX_ITEMS) { if(dry_run) return true; drop_queued_item_slot(s,dk,s->dk_item_count); id=s->dk_item_count+1u; item=&s->dk_items[s->dk_item_count++]; }
  if(!item) return false;
  if(item) {
   if(dry_run) return true;
   memset(&s->dk_item_ext[item-s->dk_items],0,sizeof s->dk_item_ext[0]);
   memset(item,0,sizeof *item); item->id=id; item->kind=kind; item->qty=qty; item->value=value;
   item->slot=slot<10u?slot:0u; item->power=power; item->durability=max_dur>0?max_dur:0; item->max_durability=item->durability; item->weight=weight;
   snprintf(item->name,sizeof item->name,"%s",name);
   push_item_event(s,item,qty);
   return true;
  }
 }
 if(max_dur<=0 && kind!=DIV_ITEM_WEAPON && kind!=DIV_ITEM_ARMOR) {
  for(uint32_t i=0;i<hero_total_items(s);i++) if(hero_item_at(s, i)->qty>0 && !hero_item_at(s, i)->equipped && hero_item_at(s, i)->kind==kind && hero_item_at(s, i)->value==value && hero_item_at(s, i)->power==power && hero_item_at(s, i)->slot==slot && hero_item_at(s, i)->max_durability==max_dur && hero_item_at(s, i)->weight==weight && !strcmp(hero_item_at(s, i)->name,name)) {
   if(hero_item_at(s, i)->qty>INT32_MAX-qty) continue;
   if(!dry_run) {
    div_sim_item_t *item = hero_item_at(s,i);
    item->qty+=qty;
    push_item_event(s,item,qty);
   }
   return true;
  }
 }
 uint32_t total=hero_total_items(s);
 div_sim_item_t *it = NULL;
 uint32_t id = 0u, item_index = total;
 for(uint32_t i=0;i<total;i++) {
  div_sim_item_t *candidate=hero_item_at(s,i);
  if(!candidate->equipped && candidate->qty<=0) { if(!dry_run) drop_queued_item_slot(s,dk,i); it=candidate; item_index=i; id=it->id ? it->id : i+1u; break; }
 }
 if(!it) {
  if(total>=DIV_SIM_TOTAL_ITEMS) return false;
  if(dry_run) return true;
  drop_queued_item_slot(s,dk,total);
  it = total < DIV_SIM_MAX_ITEMS ? &s->items[s->item_count++] : &s->extra_items[s->extra_item_count++];
  id=total+1u;
 }
 if(dry_run) return true;
 memset(&s->item_ext[item_index],0,sizeof s->item_ext[item_index]);
 memset(it,0,sizeof *it);
 it->id=id; it->kind=kind; it->qty=qty; it->value=value;
 it->slot=slot; it->power=power; it->durability=max_dur; it->max_durability=max_dur; it->weight=weight;
 snprintf(it->name,sizeof it->name,"%s",name);
 push_item_event(s,it,qty);
 return true;
}
static bool add_item_ex(div_world_sim_t *s,uint32_t kind,const char *name,int32_t qty,int32_t value,uint8_t slot,int32_t power,int32_t max_dur,int32_t weight) {
 return add_item_ex_for(s,kind,name,qty,value,slot,power,max_dur,weight,dk_controlled(s),false);
}
void div_world_sim_add_item(div_world_sim_t *s,uint32_t kind,const char *name,int32_t qty,int32_t value) {
 uint8_t slot = kind==DIV_ITEM_WEAPON ? 8u : kind==DIV_ITEM_ARMOR ? 2u : 0u;
 int32_t power = kind==DIV_ITEM_WEAPON ? 4 : kind==DIV_ITEM_ARMOR ? 2 : 0;
 int32_t dur = (kind==DIV_ITEM_WEAPON || kind==DIV_ITEM_ARMOR) ? 40 : 0;
 int32_t wt = (kind==DIV_ITEM_WEAPON || kind==DIV_ITEM_ARMOR) ? 5 : 1;
 (void)add_item_ex(s,kind,name,qty,value,slot,power,dur,wt);
}
void div_world_sim_spawn_fx(div_world_sim_t *s,uint8_t kind,double x,double y,uint32_t rgb,float max_age) {
 if(!s || !kind || max_age<=0.0f) return;
 uint32_t idx = s->fx_head % DIV_SIM_MAX_FX;
 s->fx_head = (idx + 1u) % DIV_SIM_MAX_FX;
 s->fx[idx] = (div_sim_fx_t){.active=true,.kind=kind,.x=x,.y=y,.age=0.0f,.max_age=max_age,.rgb=rgb};
}
void div_world_sim_add_popup(div_world_sim_t *s,double x,double y,uint32_t rgb,const char *text) { if(!s || !text)return; for(unsigned i=0;i<DIV_SIM_MAX_POPUPS;i++) if(!s->popups[i].active){div_sim_popup_t *p=&s->popups[i]; *p=(div_sim_popup_t){.active=true,.x=x,.y=y,.ttl=1.5f,.rgb=rgb}; snprintf(p->text,sizeof p->text,"%s",text); return;} }
static void add_xp(div_world_sim_t *s,int32_t amount) {
 if(!s || amount<=0) return;
 s->hero.xp = (amount > 100000000 - s->hero.xp) ? 100000000 : (s->hero.xp + amount);
 while(s->hero.xp>=s->hero.xp_next&&s->hero.xp_next>0){
  if(s->hero.xp_next>100000000-100||s->hero.max_hp>1000000-20||s->hero.max_mp>1000000-10||s->hero.base_atk>100000-2||s->hero.level>=INT32_MAX)break;
  s->hero.xp-=s->hero.xp_next;s->hero.xp_next+=100;s->hero.level++;
  s->hero.max_hp+=20;s->hero.max_mp+=10;s->hero.base_atk+=2;
  if (s->hero.stat_points < 100000)
      s->hero.stat_points = (s->hero.stat_points <= 100000 - 2) ? (s->hero.stat_points + 2) : 100000;
  if(s->skill_points<10000) s->skill_points++;
  if(s->is_bd && s->dk_joined) {
   if(s->dk_skill_points<10000) s->dk_skill_points++;
   if(s->dk_hero.level<INT32_MAX) s->dk_hero.level++;
   if (s->dk_hero.stat_points < 100000)
       s->dk_hero.stat_points = (s->dk_hero.stat_points <= 100000 - 2) ? (s->dk_hero.stat_points + 2) : 100000;
   if(s->dk_hero.max_hp<=1000000-20) s->dk_hero.max_hp+=20;
   if(s->dk_hero.max_mp<=1000000-10) s->dk_hero.max_mp+=10;
   if(s->dk_hero.base_atk<=100000-2) s->dk_hero.base_atk+=2;
  }
 }
 if(s->is_bd && s->dk_joined) { s->dk_hero.xp=s->hero.xp; s->dk_hero.xp_next=s->hero.xp_next; }
 div_world_sim_recalc_stats(s);
}
void div_world_sim_add_xp(div_world_sim_t *s, int32_t amount) {
 add_xp(s,amount);
}
void div_world_sim_recalc_stats(div_world_sim_t *s) {
 if(!s) return;
 int64_t atk = s->hero.base_atk, def = s->hero.base_def;
 /* Warrior passive skills (0..31) boost melee ATK/DEF. */
 for(uint32_t k=0;k<16u && k<DIV_SIM_MAX_SKILLS;k++) atk += (int32_t)s->skill_levels[k];
 for(uint32_t k=16u;k<32u && k<DIV_SIM_MAX_SKILLS;k++) def += (int32_t)s->skill_levels[k];
 if(s->warcry_timer > 0.0f) atk += 5;
 if(s->hero_ext.aura_mask & 1u) { atk += 4; def += 4; }
 /* Survivor passive skills (64..71) boost utility skills. */
 if(s->skill_levels[64] > 0) s->hero.trade_skill = (uint8_t)(1u + s->skill_levels[64]);
 if(s->skill_levels[65] > 0) s->hero.lockpick_skill = (uint8_t)(1u + s->skill_levels[65]);
 if(s->skill_levels[66] > 0) s->hero.pickpocket_skill = (uint8_t)(1u + s->skill_levels[66]);
 for(uint32_t i=0;i<hero_total_items(s);i++){
  const div_sim_item_t *it=hero_item_at_const(s, i);
  if(it->qty<=0) continue;
  if(!it->equipped) continue;
  if(it->max_durability>0 && it->durability<=0) continue;
  int64_t bonus = (int64_t)it->power + (int64_t)it->charm_bonus;
  if(it->kind==DIV_ITEM_WEAPON) atk += bonus;
  else if(it->kind==DIV_ITEM_ARMOR) def += bonus;
 }
 if(atk < 1) atk = 1;
 if(def < 0) def = 0;
 s->hero.atk = atk > 100000 ? 100000 : atk;
 s->hero.def = def > 100000 ? 100000 : def;
 if(s->is_bd && s->dk_joined) {
  atk=s->dk_hero.base_atk; def=s->dk_hero.base_def;
  if(s->dk_warcry_timer > 0.0f) atk += 5;
  if(s->dk_ext.aura_mask & 1u) { atk += 4; def += 4; }
  for(uint32_t k=0;k<16u;k++) atk+=s->dk_skill_levels[k];
  for(uint32_t k=16u;k<32u;k++) def+=s->dk_skill_levels[k];
  if(s->dk_skill_levels[64] > 0) s->dk_hero.trade_skill = (uint8_t)(1u + s->dk_skill_levels[64]);
  if(s->dk_skill_levels[65] > 0) s->dk_hero.lockpick_skill = (uint8_t)(1u + s->dk_skill_levels[65]);
  if(s->dk_skill_levels[66] > 0) s->dk_hero.pickpocket_skill = (uint8_t)(1u + s->dk_skill_levels[66]);
  for(uint32_t i=0;i<s->dk_item_count && i<DIV_SIM_MAX_ITEMS;i++) {
   const div_sim_item_t *it=&s->dk_items[i];
   if(it->qty<=0 || !it->equipped || (it->max_durability>0 && it->durability<=0)) continue;
   if(it->kind==DIV_ITEM_WEAPON) atk+=(int64_t)it->power+it->charm_bonus;
   if(it->kind==DIV_ITEM_ARMOR) def+=(int64_t)it->power+it->charm_bonus;
  }
  s->dk_hero.atk=atk<1?1:atk>100000?100000:(int32_t)atk;
  s->dk_hero.def=def<0?0:def>100000?100000:(int32_t)def;
 }
}
static int32_t carry_weight_for(const div_world_sim_t *s, bool dk) {
 if(!s) return 0;
 uint64_t wt = 0u;
 if(dk) {
  for(uint32_t i=0;i<s->dk_item_count && i<DIV_SIM_MAX_ITEMS;i++) {
   const div_sim_item_t *it = &s->dk_items[i];
   if(it->qty <= 0 || it->weight <= 0) continue;
   uint64_t add = (uint64_t)it->weight * (uint64_t)it->qty;
   if(add >= (uint64_t)INT32_MAX - wt) return INT32_MAX;
   wt += add;
  }
  return (int32_t)wt;
 }
 uint32_t total = hero_total_items(s);
 for(uint32_t i=0;i<total;i++) {
  const div_sim_item_t *it = hero_item_at_const(s, i);
  if(!it || it->qty <= 0 || it->weight <= 0) continue;
  uint64_t w = (uint64_t)it->weight, q = (uint64_t)it->qty;
  if(q > 1000000u / w) return 1000000;
  uint64_t add = w * q;
  if(add >= 1000000u - wt) return 1000000;
  wt += add;
 }
 return (int32_t)wt;
}
int32_t div_world_sim_carry_weight(const div_world_sim_t *s) {
 return carry_weight_for(s, dk_controlled(s));
}
static int32_t max_carry_weight_for(const div_world_sim_t *s, bool dk) {
 if(!s) return 100;
 int32_t str = dk ? s->dk_hero.str : s->hero.str;
 int64_t weight = 100 + (int64_t)(str > 0 ? str : 0) * 10 + (int64_t)(dk ? s->dk_skill_levels[67] : s->skill_levels[67]) * 15;
 return weight > INT32_MAX ? INT32_MAX : (weight < 100 ? 100 : (int32_t)weight);
}
int32_t div_world_sim_max_carry_weight(const div_world_sim_t *s) {
 return max_carry_weight_for(s, dk_controlled(s));
}
static void copy_entity_slot(div_world_sim_t *s, uint32_t dst, uint32_t src) {
 if (dst == src) return;
 s->entities[dst] = s->entities[src];
 s->ent_ext[dst] = s->ent_ext[src];
 memcpy(s->ent_status_timers[dst], s->ent_status_timers[src], sizeof s->ent_status_timers[dst]);
}
void div_world_sim_set_retail_mode(div_world_sim_t *s, bool retail_active) {
 if (!s) return;
 s->retail_world_active = retail_active;
 s->dd1_game_over_enabled = retail_active;
 if (!retail_active) return;
 uint32_t kept = 0u;
 for (uint32_t i = 0; i < s->entity_count; ++i) {
  if (s->entities[i].world_instance_id == 0u) {
   drop_entity_refs(s, s->entities[i].id);
   continue;
  }
  copy_entity_slot(s, kept++, i);
 }
 memset(s->ent_status_timers + kept, 0,
        (s->entity_count - kept) * sizeof s->ent_status_timers[0]);
 s->entity_count = kept;
}
static void add_entity(div_world_sim_t *s,uint32_t kind,const char *name,double x,double y,uint32_t sprite,int hp,int atk,int xp,int gold,uint32_t npc) {
 if (s->entity_count >= DIV_SIM_MAX_ENTITIES) return;
 memset(&s->ent_ext[s->entity_count], 0, sizeof s->ent_ext[s->entity_count]);
 memset(s->ent_status_timers[s->entity_count], 0, sizeof s->ent_status_timers[0]);
 if(s->entity_count>=DIV_SIM_MAX_ENTITIES){return;} uint32_t id=s->next_entity_id; while(id==0u || entity(s,id)) ++id; s->next_entity_id=id+1u; div_sim_entity_t *e=&s->entities[s->entity_count]; *e=(div_sim_entity_t){.id=id,.kind=kind,.x=x,.y=y,.home_x=x,.home_y=y,.sprite_id=sprite,.hp=hp,.max_hp=hp,.atk=atk,.xp_value=xp,.gold_value=gold,.alive=true,.npc_index=npc,.dir8=2}; snprintf(e->name,sizeof e->name,"%s",name); s->entity_count++;
}
static void add_gold(div_world_sim_t *s, int32_t amount) {
 if (!s || amount <= 0) return;
 if (s->hero.gold < 0) s->hero.gold = 0;
 s->hero.gold = (amount > 100000000 - s->hero.gold) ? 100000000 : (s->hero.gold + amount);
}
static void seed_default_entities(div_world_sim_t *s) {
 bool bd=s->is_bd; double x=s->spawn_x, y=s->spawn_y;
 add_entity(s,DIV_ENT_PORTAL,bd?"Act Portal":"Region Portal",x+48,y,0,0,0,0,0,0);
 s->entities[s->entity_count-1].portal_tx = -1; s->entities[s->entity_count-1].portal_ty = -1;
 s->entities[s->entity_count-1].portal_target_map=bd?(s->current_map_or_act<5u?s->current_map_or_act+1u:1u):(s->current_map_or_act+1u)%5u;
 if(!bd){
 if(s->current_map_or_act==0u){
 add_entity(s,DIV_ENT_NPC,"Elora the Barmaid",118*64+24,302*64+48,21500,0,0,0,0,0); s->entities[s->entity_count-1].is_merchant=true;
 add_entity(s,DIV_ENT_NPC,"Elder Healer",121*64+24,303*64+16,7000,0,0,0,0,1);
 add_entity(s,DIV_ENT_NPC,"Aleroth Watchman",116*64+32,303*64+16,17500,0,0,0,0,2); s->entities[s->entity_count-1].ai_role=DIV_AI_GUARD; s->entities[s->entity_count-1].atk=11; s->entities[s->entity_count-1].max_hp=80; s->entities[s->entity_count-1].hp=80;
 add_entity(s,DIV_ENT_BARREL,"Powder Barrel",119*64+16,305*64+16,0,0,0,0,0,0);
 add_entity(s,DIV_ENT_CHEST,"Supply Chest",116*64+32,301*64+32,0,0,0,0,45,0); s->entities[s->entity_count-1].lock_level=1;
 add_entity(s,DIV_ENT_DOOR,"Tavern Door",121*64+32,306*64,0,0,0,0,0,0);
 add_entity(s,DIV_ENT_LEVER,"Tavern Lever",120*64+48,305*64+48,0,0,0,0,0,0);
 add_entity(s,DIV_ENT_SWITCH,"Hidden Wall Switch",117*64+16,302*64+16,0,0,0,0,0,0);
 add_entity(s,DIV_ENT_TRAP,"Spike Trap",123*64+16,307*64+16,0,0,10,0,0,0);
 add_entity(s,DIV_ENT_ENEMY,"Orc Raider",122*64+32,308*64+32,4019,45,7,85,22,0);
 add_entity(s,DIV_ENT_ENEMY,"Skeleton Marauder",124*64+32,307*64+32,27500,55,9,120,30,1); s->entities[s->entity_count-1].ai_role=DIV_AI_RANGED;
 }
 /* Act 1 uses Prison unless explicitly initialized joined in Act 1 (Temple start). */
 }else if(s->current_map_or_act<=1u && !s->bd_started_joined){ add_entity(s,DIV_ENT_NPC,"Bound Spirit",172*64+24,585*64+40,0,0,0,0,0,0); s->entities[s->entity_count-1].is_merchant=true; add_entity(s,DIV_ENT_BARREL,"Cell Barrel",168*64+40,586*64+16,0,0,0,0,0,0); add_entity(s,DIV_ENT_CHEST,"Cell Footlocker",173*64+40,588*64+16,0,0,0,0,35,0); s->entities[s->entity_count-1].lock_level=1; add_entity(s,DIV_ENT_SWITCH,"Hidden Wall Switch",170*64+32,585*64+16,0,0,0,0,0,0); add_entity(s,DIV_ENT_ENEMY,"Imp Jailer",175*64+16,586*64+56,0,45,7,95,20,10u); s->entities[s->entity_count-1].ai_role=DIV_AI_CASTER;
 }else{
  uint32_t act = s->current_map_or_act;
  static const char *const k_boss[6] = { "Gate Guardian", "Gate Guardian", "Gate Guardian", "Academy Lich", "Blighted Warden", "Samuel's Champion" };
  static const char *const k_guard[6] = { "Temple Skeleton", "Temple Skeleton", "Citadel Skeleton", "Academy Sentinel", "Forest Revenant", "Citadel Knight" };
  const char *bname = act < 6u ? k_boss[act] : "Gate Guardian";
  const char *gname = act < 6u ? k_guard[act] : "Temple Skeleton";
  int sc = act > 2u ? (int)(act - 2u) : 0;
  add_entity(s,DIV_ENT_BARREL,"Temple Barrel",x+64,y+32,0,0,0,0,0,0);
  add_entity(s,DIV_ENT_NPC,"Temple Watcher",x-96,y+24,0,0,0,0,0,0); s->entities[s->entity_count-1].is_merchant=true;
  add_entity(s,DIV_ENT_CHEST,"Obelisk Chest",x+128,y+64,0,0,0,0,60+sc*25,0); s->entities[s->entity_count-1].lock_level=2;
  add_entity(s,DIV_ENT_SWITCH,"Hidden Wall Switch",x-64,y-48,0,0,0,0,0,0);
  add_entity(s,DIV_ENT_ENEMY,gname,x-128,y+96,0,60+sc*20,10+sc*3,130+sc*45,35+sc*15,20u); s->entities[s->entity_count-1].ai_role=DIV_AI_RANGED;
  add_entity(s,DIV_ENT_ENEMY,bname,x+144,y+96,0,75+sc*30,12+sc*4,160+sc*60,45+sc*20,21u); s->entities[s->entity_count-1].ai_role=DIV_AI_BOSS;
 }if (bd) for (uint32_t i=0; i<s->entity_count; ++i) {
    div_sim_entity_t *e=&s->entities[i]; const char *dir=NULL;
    if (!strcmp(e->name,"Bound Spirit") || !strcmp(e->name,"Temple Watcher")) dir="Samuel";
    else if (!strcmp(e->name,"Imp Jailer")) dir="Imp";
    else if (strstr(e->name,"Skeleton") || strstr(e->name,"Sentinel") || strstr(e->name,"Revenant") || strstr(e->name,"Knight")) dir="HumanSkeleton";
    else if (e->ai_role==DIV_AI_BOSS) dir="Gargoyle";
    if (dir) snprintf(e->creature_dir,sizeof e->creature_dir,"%s",dir);
}

}
void div_world_sim_free(div_world_sim_t *s) {
 if (!s) return;
 for (uint32_t m=0; m<6u; ++m) { free(s->cleared_instances[m]); s->cleared_instances[m]=NULL; s->cleared_instance_count[m]=0; s->cleared_instance_cap[m]=0; }
}
static void sync_bd_soulforge(div_world_sim_t *s, bool use_dk) {
 if (!s || !s->is_bd || !s->dk_joined) return;
 div_sim_hero_t *src = use_dk ? &s->dk_hero : &s->hero;
 int32_t max_hp = src->max_hp > 0 ? src->max_hp : 1;
 int32_t hp = src->hp > 0 ? (src->hp < max_hp ? src->hp : max_hp) : 0;
 s->hero.hp = hp < s->hero.max_hp ? hp : s->hero.max_hp;
 s->dk_hero.hp = hp < s->dk_hero.max_hp ? hp : s->dk_hero.max_hp;
 (void)div_ada_campaign_soulforge_sync((uint32_t)hp, (uint32_t)max_hp);
}
static void sync_bd_soulforge_ada_only(div_world_sim_t *s) {
 if (!s || !s->is_bd || !s->dk_joined) return;
 if (s->hero.hp < 0) s->hero.hp = 0;
 if (s->hero.hp > s->hero.max_hp) s->hero.hp = s->hero.max_hp;
 if (s->dk_hero.hp < 0) s->dk_hero.hp = 0;
 if (s->dk_hero.hp > s->dk_hero.max_hp) s->dk_hero.hp = s->dk_hero.max_hp;
 int32_t max_hp = s->hero.max_hp < s->dk_hero.max_hp ? s->hero.max_hp : s->dk_hero.max_hp;
 if (max_hp < 1) max_hp = 1;
 int32_t hp = s->hero.hp < s->dk_hero.hp ? s->hero.hp : s->dk_hero.hp;
 (void)div_ada_campaign_soulforge_sync((uint32_t)hp, (uint32_t)max_hp);
}
static void apply_bd_soulforge_damage(div_world_sim_t *s, bool dk_ctrl, int dmg) {
 if (dmg <= 0) return;
 uint32_t lethal = 0, shp = 0;
 (void)div_ada_campaign_soulforge_damage(dk_ctrl ? 1u : 0u, (uint32_t)dmg, &lethal, &shp);
 s->hero.hp = dmg >= s->hero.hp ? 0 : s->hero.hp - dmg;
 s->dk_hero.hp = dmg >= s->dk_hero.hp ? 0 : s->dk_hero.hp - dmg;
 int32_t max_hp = s->hero.max_hp < s->dk_hero.max_hp ? s->hero.max_hp : s->dk_hero.max_hp;
 if (max_hp < 1) max_hp = 1;
 if (lethal || shp == 0u || s->hero.hp <= 0 || s->dk_hero.hp <= 0) {
  s->hero.hp = 0;
  s->dk_hero.hp = 0;
  s->game_over = true;
 }
 int32_t hp = s->hero.hp < s->dk_hero.hp ? s->hero.hp : s->dk_hero.hp;
 (void)div_ada_campaign_soulforge_sync((uint32_t)hp, (uint32_t)max_hp);
}
static void init_bd_dk_starter(div_world_sim_t *s) {
 s->dk_item_count=2;
 s->dk_items[0]=(div_sim_item_t){.id=1,.kind=DIV_ITEM_WEAPON,.name="Death Blade",.qty=1,.equipped=true,.slot=8,.power=6,.weight=6,.durability=100,.max_durability=100};
 s->dk_items[1]=(div_sim_item_t){.id=2,.kind=DIV_ITEM_ARMOR,.name="Iron Plate",.qty=1,.equipped=true,.slot=2,.power=4,.weight=8,.durability=100,.max_durability=100};
 s->dk_skill_points=3;
}
static void init_default_merchant_stock(div_sim_item_t *items, uint32_t *count) {
 *count = 4u;
 items[0] = (div_sim_item_t){.id=101,.kind=DIV_ITEM_POTION_HP,.name="Health Potion",.qty=5,.value=25,.weight=1};
 items[1] = (div_sim_item_t){.id=102,.kind=DIV_ITEM_POTION_MP,.name="Mana Potion",.qty=5,.value=30,.weight=1};
 items[2] = (div_sim_item_t){.id=103,.kind=DIV_ITEM_WEAPON,.name="Broad Sword",.qty=1,.value=95,.slot=8u,.power=8,.durability=60,.max_durability=60,.weight=7};
 items[3] = (div_sim_item_t){.id=104,.kind=DIV_ITEM_ARMOR,.name="Chain Mail",.qty=1,.value=85,.slot=2u,.power=5,.durability=60,.max_durability=60,.weight=10};
}
/* Caller must pass uninitialized/zeroed storage; call div_world_sim_free() before re-initializing an active sim. */
void div_world_sim_init(div_world_sim_t *s,bool bd,bool joined,double x,double y) {
 if(!s){return;} memset(s,0,sizeof *s); s->next_entity_id=1u; s->is_bd=bd;s->dk_joined=joined;s->bd_started_joined=bd && joined;s->x=s->spawn_x=x;s->y=s->spawn_y=y;s->dkx=x-32;s->dky=y;s->rng_state=1;s->hero_dir8=s->dk_dir8=2;
 s->hero_yaw = (float)(3.14159265358979323846 * 0.5);
 s->dk_yaw = (float)(3.14159265358979323846 * 0.5);
 s->hero=(div_sim_hero_t){100,100,60,60,100,1,0,200,12,10,10,11,0,120,14,5,10,3,1,1,1,0};
 s->dk_hero=(div_sim_hero_t){115,115,50,50,100,1,0,200,14,9,8,13,0,0,16,7,12,5,0,0,0,0};
 s->hero_ext.max_stamina=s->hero.stamina; s->dk_ext.max_stamina=s->dk_hero.stamina;
 s->skill_points=3;
 if(bd) init_bd_dk_starter(s);
 s->skill_hotbar[0]=0u; s->skill_hotbar[1]=32u; s->skill_hotbar[2]=33u;
 s->skill_hotbar[3]=34u; s->skill_hotbar[4]=64u; s->skill_hotbar[5]=1u;
 div_world_sim_add_item(s,DIV_ITEM_POTION_HP,"Health Potion",3,25);
 div_world_sim_add_item(s,DIV_ITEM_POTION_MP,"Mana Potion",2,30);
 add_item_ex(s,DIV_ITEM_WEAPON,"Short Sword",1,45,8u,4,40,6); s->items[2].equipped=true;
 add_item_ex(s,DIV_ITEM_ARMOR,"Leather Tunic",1,35,2u,2,40,8); s->items[3].equipped=true;
 div_world_sim_add_item(s,DIV_ITEM_PYRAMID,"Teleporter Pyramid",1,0);
 div_world_sim_add_item(s,DIV_ITEM_MISC,"Charm Stone",1,25);
 div_world_sim_add_item(s,DIV_ITEM_FOOD,"Bread",2,8);
 div_world_sim_add_item(s,DIV_ITEM_KEY,"Iron Key",1,15);
 s->item_queue_len = 0u;
 s->doll_max_hp = 60; s->doll_hp = 60;
 init_default_merchant_stock(s->merchant_items, &s->merchant_item_count);
 div_world_sim_recalc_stats(s);
 s->current_map_or_act = bd ? 1u : 0u;
 sync_bd_soulforge(s, false);
 seed_default_entities(s);
}
void div_world_sim_set_map(div_world_sim_t *s, uint32_t map_or_act) {
 if (!s) return;
 if (!s->retail_world_active && s->is_bd && map_or_act >= 2u && !s->dk_joined) s->dk_joined = true;
 sync_bd_soulforge(s, false);
 if (map_or_act!=s->current_map_or_act) {
  s->current_map_or_act=map_or_act;
  memset(s->entities,0,sizeof s->entities); s->entity_count=0;
  if (!s->retail_world_active) seed_default_entities(s);
 }
 for (uint32_t i=0; i<s->entity_count; ++i)
  if (s->entities[i].kind==DIV_ENT_PORTAL && s->entities[i].npc_index!=UINT32_MAX)
   s->entities[i].portal_target_map=s->is_bd?(map_or_act<5u?map_or_act+1u:1u):(map_or_act+1u)%5u;
}
#define DIV_ASTAR_SZ 96
#define DIV_ASTAR_HALF (DIV_ASTAR_SZ / 2)
#define DIV_ASTAR_CELLS (DIV_ASTAR_SZ * DIV_ASTAR_SZ)
uint32_t div_world_sim_find_path(div_world_sim_t *s,div_world_scene_t *scene,double sx,double sy,double tx,double ty) {
 if(!s){return 0;} s->path_len=s->path_idx=0; if(!isfinite(sx)||!isfinite(sy)||!isfinite(tx)||!isfinite(ty)||fabs(sx)>1e12||fabs(sy)>1e12||fabs(tx)>1e12||fabs(ty)>1e12)return 0;
 if(!scene){if(!walk(s,scene,tx,ty))return 0;s->path_x[0]=tx;s->path_y[0]=ty;return s->path_len=1;}
 int64_t bx=(int64_t)floor(sx/64),by=(int64_t)floor(sy/64),gx=(int64_t)floor(tx/64)-bx+DIV_ASTAR_HALF,gy=(int64_t)floor(ty/64)-by+DIV_ASTAR_HALF;
 if(gx<0||gx>=DIV_ASTAR_SZ||gy<0||gy>=DIV_ASTAR_SZ)return 0;
 uint16_t g[DIV_ASTAR_CELLS]; int16_t parent[DIV_ASTAR_CELLS]; uint8_t closed[DIV_ASTAR_CELLS]={0};
 for(int i=0;i<DIV_ASTAR_CELLS;i++){g[i]=0xFFFFu;parent[i]=-1;}
 int start=DIV_ASTAR_HALF*DIV_ASTAR_SZ+DIV_ASTAR_HALF, goal=(int)gy*DIV_ASTAR_SZ+(int)gx;
 g[start]=0;
 /* Simple open-list tracking via bounded heap-free active array. */
 int16_t open_list[DIV_ASTAR_CELLS]; int open_n=0; open_list[open_n++]=(int16_t)start;
 while(open_n>0){
  int best_oi=0, cur=open_list[0];
  int dx0=abs(cur%DIV_ASTAR_SZ-(int)gx), dy0=abs(cur/DIV_ASTAR_SZ-(int)gy);
  int best_f=(int)g[cur]+10*(dx0+dy0)-6*(dx0<dy0?dx0:dy0);
  for(int oi=1;oi<open_n;oi++){
   int id=open_list[oi];
   int dx=abs(id%DIV_ASTAR_SZ-(int)gx), dy=abs(id/DIV_ASTAR_SZ-(int)gy);
   int f=(int)g[id]+10*(dx+dy)-6*(dx<dy?dx:dy);
   if(f<best_f){best_f=f;best_oi=oi;cur=id;}
  }
  open_list[best_oi]=open_list[--open_n];
  if(closed[cur]) continue;
  if(cur==goal){
   int16_t rev[DIV_ASTAR_CELLS]; int n=0;
   while(cur!=start&&cur>=0&&n<DIV_ASTAR_CELLS){rev[n++]=(int16_t)cur;cur=parent[cur];}
   if(n==0){if(!walk(s,scene,tx,ty))return 0;s->path_x[0]=tx;s->path_y[0]=ty;return s->path_len=1;}
   int step_skip = (n > DIV_SIM_MAX_PATH) ? ((n + DIV_SIM_MAX_PATH - 1) / DIV_SIM_MAX_PATH) : 1;
   for(int k=n-1;k>=0 && s->path_len<DIV_SIM_MAX_PATH;k-=step_skip){
    int v=rev[k];
    s->path_x[s->path_len]=(bx+v%DIV_ASTAR_SZ-DIV_ASTAR_HALF)*64.0+32;
    s->path_y[s->path_len]=(by+v/DIV_ASTAR_SZ-DIV_ASTAR_HALF)*64.0+32;
    s->path_len++;
   }
   if(s->path_len&&walk(s,scene,tx,ty)){s->path_x[s->path_len-1]=tx;s->path_y[s->path_len-1]=ty;}
   return s->path_len;
  }
  closed[cur]=1; int cx=cur%DIV_ASTAR_SZ, cy=cur/DIV_ASTAR_SZ;
  for(int dy=-1;dy<=1;dy++)for(int dx=-1;dx<=1;dx++){
   int nx=cx+dx, ny=cy+dy;
   if((!dx&&!dy)||nx<0||nx>=DIV_ASTAR_SZ||ny<0||ny>=DIV_ASTAR_SZ)continue;
   int ni=ny*DIV_ASTAR_SZ+nx;
   if(closed[ni]) continue;
   int64_t wx=(bx+nx-DIV_ASTAR_HALF)*64+32, wy=(by+ny-DIV_ASTAR_HALF)*64+32;
   if(!walk(s,scene,(double)wx,(double)wy))continue;
   if(dx&&dy&&(!walk(s,scene,(double)wx,(double)((by+cy-DIV_ASTAR_HALF)*64+32))||!walk(s,scene,(double)((bx+cx-DIV_ASTAR_HALF)*64+32),(double)wy)))continue;
   uint32_t ng=(uint32_t)g[cur]+(dx&&dy?14u:10u);
   if(ng<g[ni] && ng<0xFFFFu){
    if(g[ni]==0xFFFFu && open_n<DIV_ASTAR_CELLS) open_list[open_n++]=(int16_t)ni;
    g[ni]=(uint16_t)ng; parent[ni]=(int16_t)cur;
   }
  }
 }
 return 0;
}
static bool enemy_step_around(div_world_sim_t *s, div_world_scene_t *scene, div_sim_entity_t *e, double tx, double ty, double step) {
 /* Local wall-avoiding A* detour (17x17 window centered on enemy) when direct step is blocked. */
 int64_t bx=(int64_t)floor(e->x/64), by=(int64_t)floor(e->y/64);
 int gx=(int)((int64_t)floor(tx/64)-bx+8), gy=(int)((int64_t)floor(ty/64)-by+8);
 if(gx<0) gx=0;
 if(gx>16) gx=16;
 if(gy<0) gy=0;
 if(gy>16) gy=16;
 uint16_t g[289]; int16_t parent[289]; uint8_t closed[289]={0};
 for(int i=0;i<289;i++){g[i]=0xFFFFu;parent[i]=-1;}
 int start=8*17+8, goal=gy*17+gx; g[start]=0; int best_node=start, best_d=INT_MAX;
 for(int iter=0;iter<140;iter++){
  int cur=-1, best=INT_MAX;
  for(int i=0;i<289;i++) if(!closed[i]&&g[i]!=0xFFFFu){
   int dx=abs(i%17-gx), dy=abs(i/17-gy), f=(int)g[i]+10*(dx+dy);
   if(f<best){best=f;cur=i;}
  }
  if(cur<0) break;
  int h=abs(cur%17-gx)+abs(cur/17-gy);
  if(h<best_d){best_d=h;best_node=cur;}
  if(cur==goal) break;
  closed[cur]=1; int cx=cur%17, cy=cur/17;
  for(int dy=-1;dy<=1;dy++) for(int dx=-1;dx<=1;dx++){
   int nx=cx+dx, ny=cy+dy;
   if((!dx&&!dy)||nx<0||nx>=17||ny<0||ny>=17) continue;
   int64_t wx=(bx+nx-8)*64+32, wy=(by+ny-8)*64+32;
   if(!walk(s,scene,(double)wx,(double)wy)) continue;
   int ni=ny*17+nx; uint32_t ng=(uint32_t)g[cur]+(dx&&dy?14u:10u);
   if(ng<g[ni]){g[ni]=(uint16_t)ng;parent[ni]=(int16_t)cur;}
  }
 }
 if(best_node==start) return false;
 int cur=best_node;
 while(parent[cur]>=0 && parent[cur]!=start) cur=parent[cur];
 double wx=(bx+cur%17-8)*64.0+32.0, wy=(by+cur/17-8)*64.0+32.0;
 double d=dist(e->x,e->y,wx,wy); if(d<0.01) return false;
 double nx=e->x+(wx-e->x)/d*step, ny=e->y+(wy-e->y)/d*step;
 if(!walk(s,scene,nx,ny)) return false;
 e->dir8=div_world_sim_dir8_from_vec(nx-e->x,ny-e->y);
 e->x=nx; e->y=ny;
 return true;
}
bool div_world_sim_unequip_slot(div_world_sim_t *s,uint8_t slot,char *out,size_t cap){
 if(!s || slot>=10u) return false;
 if(dk_controlled(s)) {
  for(uint32_t i=0;i<s->dk_item_count && i<DIV_SIM_MAX_ITEMS;i++) if(s->dk_items[i].qty>0 && s->dk_items[i].equipped && s->dk_items[i].slot==slot) {
   s->dk_items[i].equipped=false; div_world_sim_recalc_stats(s); msg(out,cap,"Unequipped item"); return true;
  }
  msg(out,cap,"Slot is empty"); return false;
 }
 for(uint32_t i=0;i<div_world_sim_total_items(s);i++){
  if(div_world_sim_item_at(s, i)->qty>0 && div_world_sim_item_at(s, i)->equipped && div_world_sim_item_at(s, i)->slot==slot){
   div_world_sim_item_at(s, i)->equipped=false; div_world_sim_recalc_stats(s); msg(out,cap,"Unequipped item"); return true;
  }
 }
 msg(out,cap,"Slot is empty"); return false;
}
int32_t div_world_sim_repair_all_cost(const div_world_sim_t *s){
 if(!s) return 0;
 int64_t cost=0;
 for(uint32_t i=0;i<div_world_sim_total_items(s);i++){
  const div_sim_item_t *it=div_world_sim_item_at_const(s, i);
  if(it->qty<=0) continue;
  if(it->max_durability>0 && it->durability<it->max_durability) cost += (int64_t)it->max_durability - (int64_t)it->durability;
 }
 return cost>1000000 ? 1000000 : (int32_t)cost;
}
bool div_world_sim_repair_all(div_world_sim_t *s,char *out,size_t cap){
 if(!s) return false;
 int32_t cost=div_world_sim_repair_all_cost(s);
 if(cost<=0){ msg(out,cap,"All gear intact"); return false; }
 if(s->hero.gold<cost){ msg(out,cap,"Not enough gold to repair"); return false; }
 s->hero.gold-=cost;
 for(uint32_t i=0;i<div_world_sim_total_items(s);i++) {
  div_sim_item_t *it=div_world_sim_item_at(s, i);
  if(it->qty<=0) continue;
  if(it->max_durability>0) it->durability=it->max_durability;
 }
 div_world_sim_recalc_stats(s);
 party_position_t active = party_position(s, dk_controlled(s));
 div_world_sim_spawn_fx(s,DIV_FX_SPARK,*active.x,*active.y,0xffe070u,0.6f);
 msg(out,cap,"Equipment repaired"); return true;
}
static int find_item_named(const div_world_sim_t *s, uint32_t kind, const char *name) {
 for(uint32_t i=0;i<div_world_sim_total_items(s);i++)
  if(div_world_sim_item_at_const(s, i)->kind==kind && div_world_sim_item_at_const(s, i)->qty>0 && (!name || !strcmp(div_world_sim_item_at_const(s, i)->name,name))) return (int)i;
 return -1;
}
bool div_world_sim_alchemy_recipe(div_world_sim_t *s,uint32_t recipe_idx,char *out,size_t cap){
 if(!s) return false;
 bool dk=dk_controlled(s); party_position_t active=party_position(s,dk);
 if(recipe_idx==0u){
  int hp=find_item_named(s,DIV_ITEM_POTION_HP,"Health Potion");
  if(hp>=0 && div_world_sim_item_at(s, hp)->qty>=2){
   if(!add_item_ex(s,DIV_ITEM_POTION_HP,"Super Health Potion",1,65,0,0,0,1)){ msg(out,cap,"Inventory full"); return false; }
   div_world_sim_item_at(s, hp)->qty-=2; if(div_world_sim_item_at(s, hp)->qty<=0) drop_queued_item_slot(s,dk,(uint32_t)hp); add_xp(s,20);
   div_world_sim_spawn_fx(s,DIV_FX_HEAL,*active.x,*active.y,0x50e080u,0.8f);
   msg(out,cap,"Alchemy: brewed Super Health Potion"); return true;
  }
  msg(out,cap,"Need 2 Health Potions"); return false;
 } else if(recipe_idx==1u){
  int mp=find_item_named(s,DIV_ITEM_POTION_MP,"Mana Potion");
  if(mp>=0 && div_world_sim_item_at(s, mp)->qty>=2){
   if(!add_item_ex(s,DIV_ITEM_POTION_MP,"Super Mana Potion",1,70,0,0,0,1)){ msg(out,cap,"Inventory full"); return false; }
   div_world_sim_item_at(s, mp)->qty-=2; if(div_world_sim_item_at(s, mp)->qty<=0) drop_queued_item_slot(s,dk,(uint32_t)mp); add_xp(s,20);
   div_world_sim_spawn_fx(s,DIV_FX_SPARK,*active.x,*active.y,0x60a0ffu,0.8f);
   msg(out,cap,"Alchemy: brewed Super Mana Potion"); return true;
  }
  msg(out,cap,"Need 2 Mana Potions"); return false;
 } else if(recipe_idx==2u){
  int hp=find_item_named(s,DIV_ITEM_POTION_HP,"Health Potion");
  int mp=find_item_named(s,DIV_ITEM_POTION_MP,"Mana Potion");
  if(hp>=0 && mp>=0){
   if(!add_item_ex(s,DIV_ITEM_POTION_HP,"Restoration Potion",1,95,0,0,0,1)){ msg(out,cap,"Inventory full"); return false; }
   div_world_sim_item_at(s, hp)->qty--; if(div_world_sim_item_at(s, hp)->qty<=0) drop_queued_item_slot(s,dk,(uint32_t)hp); div_world_sim_item_at(s, mp)->qty--; if(div_world_sim_item_at(s, mp)->qty<=0) drop_queued_item_slot(s,dk,(uint32_t)mp); add_xp(s,30);
   div_world_sim_spawn_fx(s,DIV_FX_HEAL,*active.x,*active.y,0xffd860u,0.9f);
   msg(out,cap,"Alchemy: brewed Restoration Potion"); return true;
  }
  msg(out,cap,"Need 1 Health + 1 Mana Potion"); return false;
 } else if(recipe_idx==3u){
  int br=find_item_named(s,DIV_ITEM_FOOD,"Bread");
  int ch=find_item_named(s,DIV_ITEM_MISC,"Charm Stone");
  if(br>=0 && ch>=0){
   div_sim_hero_t *hero=dk?&s->dk_hero:&s->hero;
   if(hero->base_atk>=100000){ msg(out,cap,"Attack already at max"); return false; }
   div_world_sim_item_at(s, br)->qty--; if(div_world_sim_item_at(s, br)->qty<=0) drop_queued_item_slot(s,dk,(uint32_t)br); div_world_sim_item_at(s, ch)->qty--; if(div_world_sim_item_at(s, ch)->qty<=0) drop_queued_item_slot(s,dk,(uint32_t)ch); hero->base_atk+=1; add_xp(s,40); div_world_sim_recalc_stats(s);
   div_world_sim_spawn_fx(s,DIV_FX_SPARK,*active.x,*active.y,0xff8040u,1.0f);
   msg(out,cap,"Alchemy: drank Elixir of Power (+1 ATK)"); return true;
  }
  msg(out,cap,"Need Bread + Charm Stone"); return false;
 }
 return false;
}
bool div_world_sim_alchemy(div_world_sim_t *s,char *out,size_t cap){
 return div_world_sim_alchemy_recipe(s,0u,out,cap);
}
bool div_world_sim_item_is_charm(const div_sim_item_t *it) {
 if (!it || it->qty <= 0 || it->kind != DIV_ITEM_MISC) return false;
 const char *needle = "charm";
 for (const char *p = it->name; *p; ++p) {
  if (p != it->name && isalnum((unsigned char)p[-1])) continue;
  size_t i = 0u;
  while (needle[i] && p[i] && tolower((unsigned char)p[i]) == needle[i]) ++i;
  if (!needle[i] && !isalnum((unsigned char)p[i])) return true;
 }
 return false;
}
bool div_world_sim_socket_charm(div_world_sim_t *s,uint32_t gear_idx,uint32_t charm_idx,char *out,size_t cap){
 if(!s || gear_idx>=div_world_sim_total_items(s) || charm_idx>=div_world_sim_total_items(s)) return false;
 div_sim_item_t *g=div_world_sim_item_at(s, gear_idx), *c=div_world_sim_item_at(s, charm_idx);
 if(g->qty<=0 || (g->kind!=DIV_ITEM_WEAPON && g->kind!=DIV_ITEM_ARMOR)){ msg(out,cap,"Select weapon or armor"); return false; }
 if(!div_world_sim_item_is_charm(c)){ msg(out,cap,"Select a charm"); return false; }
 div_sim_item_ext_t *ext=dk_controlled(s)?&s->dk_item_ext[gear_idx]:&s->item_ext[gear_idx];
 if (ext->sockets_used >= (ext->sockets_max ? ext->sockets_max : 2u)) { msg(out,cap,"All charm sockets full"); return false; }
 if(g->charm_bonus>=20u){ msg(out,cap,"All charm sockets full"); return false; }
 unsigned type=0; if(strstr(c->name,"Fire")) type=1; else if(strstr(c->name,"Ice")) type=2; else if(strstr(c->name,"Poison")) type=3; else if(strstr(c->name,"Lightning")) type=4;
 ext->charm_bonuses[type]+=5; ++ext->sockets_used;
 c->qty--; if(c->qty<=0) drop_queued_item_slot(s,dk_controlled(s),charm_idx); g->charm_bonus = g->charm_bonus > 15u ? 20u : (uint8_t)(g->charm_bonus + 5u);
 div_world_sim_recalc_stats(s);
 party_position_t active = party_position(s, dk_controlled(s));
 div_world_sim_spawn_fx(s,DIV_FX_SPARK,*active.x,*active.y,0x80e0ffu,0.8f);
 msg(out,cap,"Charm socketed (+5 bonus)"); return true;
}
bool div_world_sim_learn_skill(div_world_sim_t *s,uint32_t skill_id,char *out,size_t cap){
 if(!s || skill_id>=DIV_SIM_MAX_SKILLS){ msg(out,cap,"Invalid skill"); return false; }
 bool dk=dk_controlled(s); int32_t *points=dk?&s->dk_skill_points:&s->skill_points;
 uint8_t *levels=dk?s->dk_skill_levels:s->skill_levels; div_sim_hero_t *hero=dk?&s->dk_hero:&s->hero;
 if(*points<=0){ msg(out,cap,"No skill points"); return false; }
 if(levels[skill_id]>=5u){ msg(out,cap,"Skill maxed"); return false; }
 if(skill_id>=48u && skill_id<64u && (hero->max_mp>INT32_MAX-10 || hero->mp>INT32_MAX-10)) return false;
 --*points; levels[skill_id]++;
 /* Mage passive MP boost (skills 48..63) */
 if (skill_id >= 48u && skill_id < 64u) {
    int32_t gain = hero->max_mp <= 1000000 - 10 ? 10 : (hero->max_mp < 1000000 ? 1000000 - hero->max_mp : 0);
    hero->max_mp += gain;
    if (hero->mp <= hero->max_mp - gain) hero->mp += gain; else hero->mp = hero->max_mp;
 }
 div_world_sim_recalc_stats(s);
 msg(out,cap,"Skill upgraded"); return true;
}
static void apply_status_mask(uint8_t *mask, float timers[4], uint8_t bits, float dur) {
 for (unsigned i = 0; i < 4u; ++i) {
  if (bits & (1u << i)) timers[i] = fmaxf(timers[i], dur);
 }
 *mask |= bits;
}
static int32_t resist_damage(int32_t damage, int32_t resist) {
 if (resist < -100) resist=-100;
 if (resist > 100) resist=100;
 int64_t result=(int64_t)damage*(100-resist)/100;
 return result>INT32_MAX?INT32_MAX:(int32_t)result;
}
static bool enemy_hits(div_world_sim_t *s, int32_t offense, int32_t defense) {
 if (!s->retail_world_active) return true;
 int64_t chance=50+(int64_t)offense-defense;
 if (chance<15) chance=15;
 if (chance>95) chance=95;
 return (loot_random(s)>>16)%100u<(uint32_t)chance;
}

static void tick_status_mask(uint8_t *mask, float timers[4], float dt, bool do_dot,
                             int32_t *out_dot_dmg, const int32_t *resists) {
 static const int32_t damage[4] = {3, 0, 0, 4};
 *out_dot_dmg = 0;
 for (unsigned i = 0; i < 4u; ++i) {
  uint8_t bit = (uint8_t)(1u << i);
  if (do_dot && (*mask & bit) && timers[i] > 0.0f) *out_dot_dmg += resists ? resist_damage(damage[i], resists[i==0u ? 2u : i==1u ? 1u : 0u]) : damage[i];
  timers[i] = fmaxf(0.0f, timers[i] - dt);
  if (timers[i] == 0.0f) *mask &= (uint8_t)~bit;
 }
}
static float max_status_timer(const float timers[4]) {
 return fmaxf(fmaxf(timers[0], timers[1]), fmaxf(timers[2], timers[3]));
}
static uint8_t status_bits_from_timers(const float timers[4]) {
 uint8_t mask = 0u;
 for (unsigned i = 0; i < 4u; ++i) {
  if (timers[i] > 0.0f) mask |= (uint8_t)(1u << i);
 }
 return mask;
}
static void restore_legacy_status(uint8_t *mask, float timers[4], float legacy_timer) {
 /* Legacy saves store one duration for all active statuses. */
 if (*mask && legacy_timer > 0.0f && max_status_timer(timers) == 0.0f)
  apply_status_mask(mask, timers, *mask, legacy_timer);
}
static void apply_legacy_status(uint8_t *mask, float timers[4], float *legacy_timer,
                                uint8_t bits, float dur) {
 restore_legacy_status(mask, timers, *legacy_timer);
 apply_status_mask(mask, timers, bits, dur);
 *legacy_timer = max_status_timer(timers);
}
static void apply_party_status(div_world_sim_t *s, bool dk, uint8_t bits, float dur) {
 if (dk) {
  uint8_t mask = status_bits_from_timers(s->dk_status_timers);
  apply_status_mask(&mask, s->dk_status_timers, bits, dur);
 } else {
  apply_legacy_status(&s->hero_status_mask, s->hero_status_timers, &s->hero_status_timer, bits, dur);
 }
}
static bool name_has(const char *s, const char *word) {
 for (; *s; ++s) { size_t i=0; while (word[i] && s[i] && tolower((unsigned char)s[i])==word[i]) ++i; if (!word[i]) return true; }
 return false;
}
static bool named_skill(div_world_sim_t *s, uint32_t id, div_story_runtime_t *story,
                        div_sim_entity_t *target, double tx, double ty, div_world_scene_t *scene, char *out, size_t cap, bool *matched) {
 const char *n=s->retail_skill_names[id]; bool dk=dk_controlled(s);
 *matched=name_has(n,"summon")||name_has(n,"skeleton")||name_has(n,"elemental")||name_has(n,"fade")||name_has(n,"invis")||name_has(n,"shadow")||name_has(n,"elven")||name_has(n,"sight")||name_has(n,"identify")||name_has(n,"heal")||name_has(n,"restor")||name_has(n,"bless")||name_has(n,"aura")||name_has(n,"telekinesis")||name_has(n,"unlock")||name_has(n,"meteor")||name_has(n,"fireball")||name_has(n,"poison")||name_has(n,"whirlwind")||name_has(n,"spin")||name_has(n,"chain")||name_has(n,"lightning")||name_has(n,"freeze")||name_has(n,"frost")||name_has(n,"ice")||name_has(n,"rush")||name_has(n,"charge")||name_has(n,"curse")||name_has(n,"blind");
 if (!*matched) return false;
 div_sim_hero_t *h=dk?&s->dk_hero:&s->hero; div_sim_hero_ext_t *ext=dk?&s->dk_ext:&s->hero_ext;
 party_position_t p=party_position(s,dk); float *cd=dk?s->dk_skill_cds:s->skill_cds;
 int32_t damage=18+h->intel+(int32_t)(dk?s->dk_skill_levels[id]:s->skill_levels[id])*8;
 if (h->mp<8) { msg(out,cap,"Not enough mana"); return false; }
 if (name_has(n,"summon") || name_has(n,"skeleton") || name_has(n,"elemental")) {
  if (s->entity_count>=DIV_SIM_MAX_ENTITIES) return false;
  add_entity(s,DIV_ENT_NPC,"Summon",*p.x+32,*p.y,0,50,h->atk,0,0,UINT32_MAX);
  s->ent_ext[s->entity_count-1].is_summon=true; s->ent_ext[s->entity_count-1].summon_ttl=45.0f;
 } else if (name_has(n,"fade") || name_has(n,"invis") || name_has(n,"shadow")) {
  ext->invisible_timer=8.0f; for(uint32_t i=0;i<s->entity_count;++i) s->entities[i].aggro=false;
 } else if (name_has(n,"elven") || name_has(n,"sight")) s->extra_sight_radius=4u;
 else if (name_has(n,"identify")) {
  uint32_t count=dk?s->dk_item_count:div_world_sim_total_items(s), i=0;
  for (;i<count;++i) if ((dk?s->dk_item_ext[i].unidentified:s->item_ext[i].unidentified)) break;
  if(i==count) { msg(out,cap,"No unidentified item"); return false; }
  if(dk) s->dk_item_ext[i].unidentified=false; else s->item_ext[i].unidentified=false;
 } else if(name_has(n,"heal") || name_has(n,"restor")) {
  if(h->hp>=h->max_hp) return false;
  h->hp+=h->max_hp-h->hp<40?h->max_hp-h->hp:40; sync_bd_soulforge(s,dk);
 } else if(name_has(n,"bless") || name_has(n,"aura")) { ext->aura_mask|=1u; div_world_sim_recalc_stats(s); }
 else if(name_has(n,"telekinesis") || name_has(n,"unlock")) {
  bool unlock=name_has(n,"unlock"); div_sim_entity_t *best=NULL; double limit=unlock?180.0:260.0;
  for(uint32_t i=0;i<s->entity_count;++i) { div_sim_entity_t *e=&s->entities[i]; double d=dist(*p.x,*p.y,e->x,e->y);
   if(d<=limit && (unlock?((e->kind==DIV_ENT_DOOR || e->kind==DIV_ENT_CHEST) && e->lock_level):((e->kind==DIV_ENT_LOOT && !e->looted) || e->kind==DIV_ENT_BARREL))) { best=e; limit=d; } }
  if(!best) return false;
  if(unlock) best->lock_level=0; else { best->x=*p.x+24; best->y=*p.y; }
 } else {
  bool fire=name_has(n,"meteor")||name_has(n,"fireball"), poison=name_has(n,"poison");
  bool spin=name_has(n,"whirlwind")||name_has(n,"spin"), chain=name_has(n,"chain")||name_has(n,"lightning");
  bool frost=name_has(n,"freeze")||name_has(n,"frost")||name_has(n,"ice");
  bool rush=name_has(n,"rush")||name_has(n,"charge"), curse=name_has(n,"curse")||name_has(n,"blind");
  if(rush && !target) return false;
  if(rush && !scene && dist(*p.x,*p.y,target->x,target->y)>120.0) { msg(out,cap,"Out of range"); return false; }
  double rush_x=*p.x, rush_y=*p.y; bool blocked=false;
  if(rush && scene) {
   double dx=(tx-*p.x)*0.5, dy=(ty-*p.y)*0.5, distance=hypot(dx,dy);
   if(isfinite(distance) && distance>0.0) {
    double step=distance<1.0?distance:1.0, vx=dx/distance*step, vy=dy/distance*step;
    for(unsigned i=0;i<4096u && distance>0.0;++i) {
     double scale=distance<step?distance/step:1.0, nx=*p.x+vx*scale, ny=*p.y+vy*scale;
     if(nx<(double)INT64_MIN || nx>=(double)INT64_MAX || ny<(double)INT64_MIN || ny>=(double)INT64_MAX || !walk(s,scene,nx,ny)) { blocked=true; break; }
     *p.x=nx; *p.y=ny; distance-=step;
    }
   }
  }
  if(rush && scene) {
   double dx=target->x-*p.x, dy=target->y-*p.y, distance=hypot(dx,dy);
   if(!isfinite(distance) || distance>4096.0) blocked=true;
   else {
    blocked=false;
    for(double d=1.0; d<distance+1.0; d+=1.0) {
     double scale=fmin(d,distance)/distance, x=*p.x+dx*scale, y=*p.y+dy*scale;
     if(x<(double)INT64_MIN || x>=(double)INT64_MAX || y<(double)INT64_MIN || y>=(double)INT64_MAX || !walk(s,scene,x,y)) { blocked=true; break; }
    }
   }
  }
  if(rush && (blocked || dist(*p.x,*p.y,target->x,target->y)>120.0)) {
   if(*p.x==rush_x && *p.y==rush_y) { msg(out,cap,"Target blocked"); return false; }
   h->mp-=8; cd[id]=2.0f; msg(out,cap,"Skill used"); return true;
  }
  if(fire||poison||spin) {
   double cx=spin?*p.x:tx, cy=spin?*p.y:ty, radius=spin?120.0:110.0;
   uint32_t ids[DIV_SIM_MAX_ENTITIES], count=0;
   for(uint32_t i=0;i<s->entity_count;++i) { div_sim_entity_t *e=&s->entities[i];
    if(e->kind==DIV_ENT_ENEMY && e->alive && dist(cx,cy,e->x,e->y)<=radius) ids[count++]=e->id; }
   for(uint32_t k=0;k<count;++k) { div_sim_entity_t *e=entity(s,ids[k]); if(!e || e->kind!=DIV_ENT_ENEMY || !e->alive) continue;
    uint32_t i=(uint32_t)(e-s->entities);
    if(fire||poison) apply_legacy_status(&e->status_mask,s->ent_status_timers[i],&e->status_timer,fire?DIV_STATUS_BURN:DIV_STATUS_POISON,3.5f);
    div_world_sim_apply_enemy_damage(s,story,e,damage); }
  } else {
   if(!target) return false;
   uint32_t used[3]={UINT32_MAX,UINT32_MAX,UINT32_MAX}; double x=target->x,y=target->y;
   for(unsigned hop=0;hop<(chain?3u:1u);++hop) { div_sim_entity_t *e=hop?NULL:target; double best=160.0;
    if(hop) for(uint32_t i=0;i<s->entity_count;++i) { div_sim_entity_t *c=&s->entities[i]; double d=dist(x,y,c->x,c->y); if(c->kind==DIV_ENT_ENEMY&&c->alive&&i!=used[0]&&i!=used[1]&&d<=best) {e=c;best=d;} }
    if(!e) break;
    uint32_t i=(uint32_t)(e-s->entities); used[hop]=i; x=e->x; y=e->y;
    if(frost||curse) apply_legacy_status(&e->status_mask,s->ent_status_timers[i],&e->status_timer,frost?DIV_STATUS_FREEZE:DIV_STATUS_STUN,3.5f);
    div_world_sim_apply_enemy_damage(s,story,e,damage);
   }
  }
 }
 h->mp-=8; cd[id]=2.0f; msg(out,cap,"Skill used"); return true;
}
static bool use_skill_target(div_world_sim_t *s,uint32_t skill_id,div_story_runtime_t *story,div_sim_entity_t *target,div_world_scene_t *scene,char *out,size_t cap,bool allow_nearest){
 if(!s || skill_id>=DIV_SIM_MAX_SKILLS) return false;
 bool dk_ctrl = dk_controlled(s);
 div_sim_hero_t *hero=dk_ctrl?&s->dk_hero:&s->hero;
 float *cds=dk_ctrl?s->dk_skill_cds:s->skill_cds;
 uint8_t *levels=dk_ctrl?s->dk_skill_levels:s->skill_levels;
 if(levels[skill_id]==0u){ msg(out,cap,"Skill not learned"); return false; }
 if(cds[skill_id]>0.0f){ msg(out,cap,"Skill on cooldown"); return false; }
 int32_t lv = (int32_t)levels[skill_id];
 party_position_t active = party_position(s, dk_ctrl);
 if(s->retail_skill_names[skill_id][0]) { div_sim_entity_t *t=target?target:(allow_nearest?nearest(s):NULL); bool matched; bool result=named_skill(s,skill_id,story,t,t?t->x:*active.x,t?t->y:*active.y,scene,out,cap,&matched); if(matched) return result; }
 if(skill_id<32u){
  /* Warrior path: melee burst / whirlwind / stun bash / war cry */
  if(!allow_nearest && !target && skill_id%4u!=3u){ msg(out,cap,"No target"); return false; }
  if(hero->mp<8){ msg(out,cap,"Not enough mana"); return false; }
  hero->mp-=8; cds[skill_id]=2.5f;
  if(skill_id%4u==3u){
   if(dk_ctrl) s->dk_warcry_timer=8.0f; else s->warcry_timer=8.0f; div_world_sim_recalc_stats(s);
   div_world_sim_spawn_fx(s,DIV_FX_SPARK,*active.x,*active.y,0xffb040u,0.7f);
   msg(out,cap,"War Cry (+5 ATK)"); return true;
  }
  int32_t dmg = hero->atk + lv * 6;
  uint32_t hits = 0;
  for(uint32_t i=0;i<s->entity_count;i++){
   div_sim_entity_t *e=&s->entities[i];
   if(e->kind==DIV_ENT_ENEMY && e->alive && dist(*active.x,*active.y,e->x,e->y)<140.0 &&
      (skill_id%4u!=0u || !target || e==target)){
    if(skill_id%4u==2u) apply_legacy_status(&e->status_mask, s->ent_status_timers[i],
                                           &e->status_timer, DIV_STATUS_STUN, 2.0f);
    div_world_sim_apply_enemy_damage(s,story,e,dmg); hits++;
    if(skill_id%4u==0u) break;
   }
  }
  div_world_sim_spawn_fx(s,DIV_FX_HIT,*active.x,*active.y,0xffe060u,0.45f);
  msg(out,cap,hits?"Warrior skill struck!":"Swung at air"); return true;
 } else if(skill_id<64u){
  /* Mage path: elemental spells + heal */
  if(skill_id%4u==3u) { if(!dk_ctrl) { if(div_world_sim_cast_heal(s,out,cap)) { cds[skill_id]=2.0f; return true; } return false; } if(hero->mp<12 || hero->hp>=hero->max_hp) { msg(out,cap,"Cannot heal"); return false; } hero->mp-=12; hero->hp+=hero->max_hp-hero->hp<40?hero->max_hp-hero->hp:40; sync_bd_soulforge(s,true); cds[skill_id]=2.0f; div_world_sim_spawn_fx(s,DIV_FX_HEAL,*active.x,*active.y,0x50e080u,0.5f); msg(out,cap,"Healed"); return true; }
  div_sim_entity_t *t=target?target:(allow_nearest?nearest(s):NULL);
  if(!t){ msg(out,cap,"No target"); return false; }
  if(hero->mp<12){ msg(out,cap,"Not enough mana"); return false; }
  hero->mp-=12; cds[skill_id]=2.0f;
  int32_t dmg = 18 + hero->intel + lv * 8;
  uint8_t st = (skill_id%4u==0u)?DIV_STATUS_BURN:(skill_id%4u==1u)?DIV_STATUS_FREEZE:DIV_STATUS_POISON;
  apply_legacy_status(&t->status_mask, s->ent_status_timers[t - s->entities], &t->status_timer, st, 3.5f);
  div_world_sim_spawn_fx(s,(st==DIV_STATUS_FREEZE)?DIV_FX_ICE:(st==DIV_STATUS_POISON)?DIV_FX_POISON:DIV_FX_FIRE,t->x,t->y,(st==DIV_STATUS_FREEZE)?0x60d0ffu:(st==DIV_STATUS_POISON)?0x50d040u:0xff7020u,0.6f);
  div_world_sim_apply_enemy_damage(s,story,t,dmg);
  msg(out,cap,"Spell cast!"); return true;
 } else {
  /* Survivor path: backstab, haste escape, or utility */
  if(skill_id%4u==1u){
   if(dk_ctrl) s->dk_haste_timer=6.0f; else s->haste_timer=6.0f; cds[skill_id]=6.0f;
   div_world_sim_spawn_fx(s,DIV_FX_SPARK,*active.x,*active.y,0x90ffd0u,0.5f);
   msg(out,cap,"Shadow Haste active!"); return true;
  }
  div_sim_entity_t *t=target?target:(allow_nearest?nearest(s):NULL);
  if(t && dist(*active.x,*active.y,t->x,t->y)<180.0){
   cds[skill_id]=2.0f;
   div_world_sim_spawn_fx(s,DIV_FX_HIT,t->x,t->y,0xd060ffu,0.4f);
   div_world_sim_apply_enemy_damage(s,story,t,hero->atk*2+lv*4);
   msg(out,cap,"Backstab critical!"); return true;
  }
  if(div_world_sim_alchemy(s,out,cap)) { cds[skill_id]=2.0f; return true; }
  return false;
 }
}
bool div_world_sim_use_skill(div_world_sim_t *s,uint32_t skill_id,div_story_runtime_t *story,char *out,size_t cap){ return use_skill_target(s,skill_id,story,NULL,NULL,out,cap,true); }
bool div_world_sim_use_skill_scene(div_world_sim_t *s,div_world_scene_t *scene,uint32_t skill_id,div_story_runtime_t *story,char *out,size_t cap){ return use_skill_target(s,skill_id,story,NULL,scene,out,cap,true); }
bool div_world_sim_set_doll_class(div_world_sim_t *s,uint8_t doll_class,char *out,size_t cap){
 if(!s || !s->is_bd || doll_class>DIV_DOLL_ROGUE){ msg(out,cap,"Invalid doll class"); return false; }
 static const char *const k_names[4]={"Warrior","Mage","Ranger","Rogue"};
 s->doll_class=doll_class;
 char b[64]; snprintf(b,sizeof b,"Summoning Doll class: %s",k_names[doll_class]);
 msg(out,cap,b); return true;
}
bool div_world_sim_enter_battlefield(div_world_sim_t *s,char *out,size_t cap){
 if(!s || !s->is_bd){ msg(out,cap,"Battlefields are BD-only"); return false; }
 if (s->retail_world_active && !s->bd_bf_unlocked) {
  bool found=false; for(uint32_t i=0;i<div_world_sim_total_items(s);++i) { const div_sim_item_t *it=div_world_sim_item_at_const(s,i); if(it->qty>0 && strstr(it->name,"Battlefield") && strstr(it->name,"Key")) { found=true; break; } }
  if(!found) { msg(out,cap,"Need a Battlefield Key"); return false; } s->bd_bf_unlocked=true;
 }
 if(!s->in_battlefield){
  s->bf_return_map=s->current_map_or_act; s->bf_return_x=s->x; s->bf_return_y=s->y;
  s->in_battlefield=true; s->bf_floor=1u;
 } else {
  s->bf_floor++;
 }
 s->entity_count=0; memset(s->entities,0,sizeof s->entities);
 s->x=s->spawn_x; s->y=s->spawn_y;
 int scale=(int)s->bf_floor;
 add_entity(s,DIV_ENT_PORTAL,"BF Exit Rift",s->x-64,s->y,0,0,0,0,0,UINT32_MAX);
 add_entity(s,DIV_ENT_CHEST,"BF Treasure Chest",s->x+96,s->y-32,0,0,0,0,40*scale,0);
 s->entities[s->entity_count-1].lock_level=(uint8_t)(scale<4?scale:4);
 for(int i=0;i<2+(scale>3?3:scale);i++){
  char ename[40]; snprintf(ename,sizeof ename,"Rift Fiend F%d #%d",scale,i+1);
  add_entity(s,DIV_ENT_ENEMY,ename,s->x+120+i*48,s->y+48+(i%2)*48,0,35+scale*20,6+scale*3,75*scale,20*scale,30u+(uint32_t)i);
  s->entities[s->entity_count-1].ai_role=(uint8_t)(i%3);
 }
 char b[64]; snprintf(b,sizeof b,"Entered Battlefield Floor %u",s->bf_floor);
 msg(out,cap,b); return true;
}
bool div_world_sim_exit_battlefield(div_world_sim_t *s,char *out,size_t cap){
 if(!s || !s->in_battlefield) return false;
 s->in_battlefield=false; s->bf_floor=0u;
 s->x=s->bf_return_x; s->y=s->bf_return_y;
 uint32_t m=s->bf_return_map?s->bf_return_map:1u;
 s->current_map_or_act=m; s->entity_count=0; memset(s->entities,0,sizeof s->entities);
 seed_default_entities(s);
 msg(out,cap,"Returned from Battlefield"); return true;
}
void div_world_sim_respawn(div_world_sim_t *s){
 if(!s) return;
 s->game_over=false;
 s->hero.hp=s->hero.max_hp*3/5;
 s->dk_hero.hp=s->dk_hero.max_hp*3/5;
 sync_bd_soulforge(s, false);
 s->x=s->spawn_x; s->y=s->spawn_y;
 s->dkx=s->spawn_x-32; s->dky=s->spawn_y;
 s->path_len=s->path_idx=0;
}
void div_world_sim_apply_xp_table(div_world_sim_t *s, const uint32_t *xp_table, uint32_t count){
 if(!s || !xp_table || count==0u || s->hero.level<1) return;
 uint32_t idx = (uint32_t)s->hero.level < count ? (uint32_t)s->hero.level : count - 1u;
 if(idx + 1u < count && xp_table[idx + 1u] > 0u) idx = idx + 1u;
 uint32_t req = xp_table[idx];
 if(req > 0u && req <= 100000000u) { s->hero.xp_next = (int32_t)req; if(s->is_bd && s->dk_joined) s->dk_hero.xp_next = (int32_t)req; }
}
bool div_world_sim_enchant(div_world_sim_t *s,char *out,size_t cap){
 if(!s) return false;
 int32_t widx=-1, cidx=-1;
 for(uint32_t i=0;i<div_world_sim_total_items(s);i++){
  if(div_world_sim_item_at(s, i)->qty<=0) continue;
  if(div_world_sim_item_at(s, i)->equipped && div_world_sim_item_at(s, i)->kind==DIV_ITEM_WEAPON) widx=(int32_t)i;
  if(div_world_sim_item_is_charm(div_world_sim_item_at(s, i)) && cidx<0) cidx=(int32_t)i;
 }
 if(widx<0){ msg(out,cap,"Equip a weapon first"); return false; }
 if(div_world_sim_item_at(s, widx)->charm_bonus>=20u){ msg(out,cap,"Weapon already at max enchant"); return false; }
 if(cidx>=0) { div_world_sim_item_at(s, cidx)->qty--; if(div_world_sim_item_at(s, cidx)->qty<=0) drop_queued_item_slot(s,dk_controlled(s),(uint32_t)cidx); }
 else if(s->hero.gold>=30) s->hero.gold-=30;
 else { msg(out,cap,"Need Charm Stone or 30g"); return false; }
 div_sim_item_t *weapon = div_world_sim_item_at(s, widx);
 weapon->charm_bonus = weapon->charm_bonus > 18u ? 20u : (uint8_t)(weapon->charm_bonus + 2u);
 div_world_sim_recalc_stats(s);
 party_position_t active = party_position(s, dk_controlled(s));
 div_world_sim_spawn_fx(s,DIV_FX_SPARK,*active.x,*active.y,0x80d0ffu,0.9f);
 msg(out,cap,"Enchanted weapon (+2 charm)"); return true;
}
static bool lockpick_for(div_world_sim_t *s,uint32_t entity_id,bool dk,char *out,size_t cap){
 if(!s) return false;
 div_sim_entity_t *e=entity(s,entity_id);
 if(!e || (e->kind!=DIV_ENT_CHEST && e->kind!=DIV_ENT_DOOR)){ msg(out,cap,"Nothing to lockpick"); return false; }
 if(e->lock_level==0u){ msg(out,cap,"Not locked"); return false; }
 const div_sim_hero_t *active=dk?&s->dk_hero:&s->hero;
 int32_t check = (int32_t)active->lockpick_skill + active->agi / 5;
 bool has_key = party_has_item_kind(s,DIV_ITEM_KEY);
 if(has_key || check >= (int32_t)e->lock_level){
  e->lock_level=0u; e->open=true; add_xp(s,25);
  div_world_sim_spawn_fx(s,DIV_FX_SPARK,e->x,e->y,0xffd060u,0.6f);
  msg(out,cap,has_key?"Unlocked with key":"Lock picked!"); return true;
 }
 msg(out,cap,"Lockpick failed"); return false;
}
bool div_world_sim_lockpick(div_world_sim_t *s,uint32_t entity_id,char *out,size_t cap){
 return lockpick_for(s,entity_id,dk_controlled(s),out,cap);
}
bool div_world_sim_pickpocket(div_world_sim_t *s,uint32_t entity_id,char *out,size_t cap){
 if(!s) return false;
 bool dk=dk_controlled(s); div_sim_hero_t *hero=dk?&s->dk_hero:&s->hero;
 div_sim_entity_t *e=entity(s,entity_id);
 if(!e || e->kind!=DIV_ENT_NPC || !e->alive){ msg(out,cap,"No NPC target"); return false; }
 s->rng_state = s->rng_state * 1664525u + 1013904223u;
 uint32_t roll = (s->rng_state >> 16) % 100u;
 uint32_t chance = (uint32_t)(30 + hero->pickpocket_skill * 15 + hero->agi);
 if(chance > 90u) chance = 90u;
 if(roll < chance){
  add_gold(s,18); add_xp(s,15);
  msg(out,cap,"Pickpocketed 18 gold"); return true;
 }
 if(hero->crime_heat<100u) hero->crime_heat+=25u;
 for(uint32_t i=0;i<s->entity_count;i++){
  div_sim_entity_t *g=&s->entities[i];
  if(g->ai_role==DIV_AI_GUARD && g->alive){ g->kind=DIV_ENT_ENEMY; g->aggro=true; }
 }
 party_position_t active=party_position(s,dk);
 div_world_sim_add_popup(s,*active.x,*active.y-24,0xff4040u,"CAUGHT!");
 msg(out,cap,"Caught pickpocketing! Guards alerted"); return false;
}
int32_t div_world_sim_barter_buy_pct(const div_world_sim_t *s){
 if(!s) return 120;
 bool dk=dk_controlled(s); const div_sim_hero_t *hero=dk?&s->dk_hero:&s->hero;
 int32_t p = 130 - (int32_t)hero->trade_skill * 6 - hero->intel;
 return p < 85 ? 85 : p > 150 ? 150 : p;
}
int32_t div_world_sim_barter_sell_pct(const div_world_sim_t *s){
 if(!s) return 40;
 bool dk=dk_controlled(s); const div_sim_hero_t *hero=dk?&s->dk_hero:&s->hero;
 int32_t p = 35 + (int32_t)hero->trade_skill * 6 + hero->intel / 2;
 return p < 20 ? 20 : p > 80 ? 80 : p;
}
bool div_world_sim_buy_item(div_world_sim_t *s,uint32_t merchant_idx,char *out,size_t cap){
 if(!s || merchant_idx>=s->merchant_item_count) return false;
 div_sim_item_t *m=&s->merchant_items[merchant_idx];
 if(m->qty<=0){ msg(out,cap,"Out of stock"); return false; }
 int32_t price=(int32_t)((int64_t)m->value*div_world_sim_barter_buy_pct(s)/100); if(price<1) price=1;
 if(s->hero.gold<price){ msg(out,cap,"Not enough gold"); return false; }
 bool gear=m->kind==DIV_ITEM_WEAPON || m->kind==DIV_ITEM_ARMOR || m->max_durability>0;
 uint32_t dest=div_world_sim_total_items(s);
 if(gear) for(uint32_t i=0;i<dest;i++) { div_sim_item_t *item=div_world_sim_item_at(s,i); if(!item->equipped && item->qty<=0) { dest=i; break; } }
 if(!add_item_ex(s,m->kind,m->name,1,m->value,m->slot,m->power,m->max_durability,m->weight)){ msg(out,cap,"Inventory full"); return false; }
 if(gear) { div_sim_item_t *item=div_world_sim_item_at(s,dest); uint32_t id=item->id; *item=*m; item->id=id; item->qty=1; item->equipped=false; if(dk_controlled(s)) s->dk_item_ext[dest]=s->merchant_item_ext[merchant_idx]; else s->item_ext[dest]=s->merchant_item_ext[merchant_idx]; }
 s->hero.gold-=price; m->qty--;
 if(s->merchant_count && s->active_merchant_slot<s->merchant_count) { div_sim_merchant_t *merchant=&s->merchants[s->active_merchant_slot]; merchant->items[merchant_idx]=*m; if(merchant->gold<=INT32_MAX-price) merchant->gold+=price; }
 msg(out,cap,"Item purchased"); return true;
}
bool div_world_sim_sell_item(div_world_sim_t *s,uint32_t item_idx,char *out,size_t cap){
 if(!s) return false;
 uint32_t total=div_world_sim_total_items(s);
 if(item_idx>=total) return false;
 div_sim_item_t *it=div_world_sim_item_at(s, item_idx);
 if(!it || it->qty<=0 || it->kind==DIV_ITEM_PYRAMID || it->equipped){ msg(out,cap,"Cannot sell item"); return false; }
 int32_t price=(int32_t)((int64_t)it->value*div_world_sim_barter_sell_pct(s)/100); if(price<1) price=1;
 if(s->merchant_item_count>=DIV_SIM_MAX_MERCHANT_ITEMS) {
  uint32_t stock=0; while(stock<DIV_SIM_MAX_MERCHANT_ITEMS && s->merchant_items[stock].qty>0) ++stock;
  if(stock==DIV_SIM_MAX_MERCHANT_ITEMS) { msg(out,cap,"Merchant inventory full"); return false; }
 }
 if(s->merchant_count && s->active_merchant_slot<s->merchant_count) { div_sim_merchant_t *m=&s->merchants[s->active_merchant_slot]; if(s->retail_world_active && m->gold<price) { msg(out,cap,"Merchant cannot afford item"); return false; } uint32_t stock=0; while(stock<s->merchant_item_count && s->merchant_items[stock].qty>0) ++stock; if(stock<DIV_SIM_MAX_MERCHANT_ITEMS) { m->items[stock]=*it; m->items[stock].qty=1; memset(&s->merchant_item_ext[stock],0,sizeof s->merchant_item_ext[stock]); s->merchant_item_ext[stock]=dk_controlled(s)?s->dk_item_ext[item_idx]:s->item_ext[item_idx]; s->merchants_item_ext[s->active_merchant_slot][stock]=s->merchant_item_ext[stock]; if(stock==m->item_count) ++m->item_count; memcpy(s->merchant_items,m->items,sizeof m->items); s->merchant_item_count=m->item_count; } if(s->retail_world_active) m->gold-=price; }
 it->qty--; if(it->qty==0) { it->equipped=false; drop_queued_item_slot(s,dk_controlled(s),item_idx); } add_gold(s,price);
 msg(out,cap,"Item sold"); return true;
}
bool div_world_sim_toggle_doll(div_world_sim_t *s,char *out,size_t cap){
 if(!s || !s->is_bd){ msg(out,cap,"Summoning Doll is BD-only"); return false; }
 if(s->doll_active){ s->doll_active=false; msg(out,cap,"Summoning Doll dismissed"); return true; }
 bool dk=dk_controlled(s); div_sim_hero_t *hero=dk?&s->dk_hero:&s->hero;
 party_position_t active=party_position(s,dk);
 if(hero->mp<10){ msg(out,cap,"Not enough mana"); return false; }
 int64_t hp=60+(int64_t)(hero->level>0?hero->level:1)*10;
 if(hp>1000000) hp=1000000;
 hero->mp-=10; s->doll_active=true; s->doll_max_hp=(int32_t)hp; s->doll_hp=s->doll_max_hp;
 s->doll_x=*active.x+40; s->doll_y=*active.y+16; s->doll_attack_cd=0.0f;
 div_world_sim_spawn_fx(s,DIV_FX_SPARK,s->doll_x,s->doll_y,0xc080ffu,0.8f);
 msg(out,cap,"Summoning Doll active"); return true;
}
static bool apply_consumable_item(div_world_sim_t *s,div_sim_item_t *it,bool dk,bool item_dk,uint32_t slot,char *out,size_t cap){
 div_sim_hero_t *hero=dk?&s->dk_hero:&s->hero;
 if(hero->max_hp<=0 || hero->hp<0 || hero->hp>hero->max_hp || hero->max_mp<=0 || hero->mp<0 || hero->mp>hero->max_mp) return false;
 party_position_t active = party_position(s, dk);
 if(!strcmp(it->name,"Restoration Potion")) {
  if(hero->hp>=hero->max_hp && hero->mp>=hero->max_mp) { msg(out,cap,"Cannot use item"); return false; }
  hero->hp=hero->max_hp; hero->mp=hero->max_mp; sync_bd_soulforge(s,dk); it->qty--; if(it->qty<=0) drop_queued_item_slot(s,item_dk,slot); div_world_sim_spawn_fx(s,DIV_FX_HEAL,*active.x,*active.y,0xffd860u,0.6f); msg(out,cap,"Fully restored!"); return true;
 }
 int32_t *v=NULL,max=0,amount=0;
 if(it->kind==DIV_ITEM_POTION_HP || it->kind==DIV_ITEM_FOOD) { v=&hero->hp; max=hero->max_hp; amount=!strcmp(it->name,"Super Health Potion")?95:(it->kind==DIV_ITEM_FOOD?15:50); }
 else if(it->kind==DIV_ITEM_POTION_MP) { v=&hero->mp; max=hero->max_mp; amount=!strcmp(it->name,"Super Mana Potion")?85:40; }
 if(!v || *v>=max) { msg(out,cap,"Cannot use item"); return false; }
 if(amount>max-*v) *v=max; else *v+=amount;
 if(it->kind==DIV_ITEM_POTION_HP || it->kind==DIV_ITEM_FOOD) sync_bd_soulforge(s,dk);
 it->qty--; if(it->qty<=0) drop_queued_item_slot(s,item_dk,slot); div_world_sim_spawn_fx(s,DIV_FX_HEAL,*active.x,*active.y,0x50e080u,0.5f); msg(out,cap,"Item used"); return true;
}
static bool use_pyramid_for(div_world_sim_t *s,bool dk,char *out,size_t cap);
static bool use_item_ex(div_world_sim_t *s,uint32_t i,bool pos_dk,bool pool_dk,char *out,size_t cap){
 bool dk=pool_dk;
 if(!s || (dk && !s->dk_joined)) return false;
 uint32_t count=dk?s->dk_item_count:hero_total_items(s);
 if(i>=count || (dk && i>=DIV_SIM_MAX_ITEMS)) return false;
 div_sim_item_t *it=dk?&s->dk_items[i]:hero_item_at(s,i);
 if(it->qty<=0) return false;
 if(it->kind==DIV_ITEM_PYRAMID) return use_pyramid_for(s,pos_dk,out,cap);
 if(it->kind==DIV_ITEM_WEAPON || it->kind==DIV_ITEM_ARMOR) {
  for(uint32_t j=0;j<count && (!dk || j<DIV_SIM_MAX_ITEMS);j++) { div_sim_item_t *other=dk?&s->dk_items[j]:hero_item_at(s,j); if(other->slot==it->slot) other->equipped=false; }
  it->equipped=true; div_world_sim_recalc_stats(s); msg(out,cap,"Equipped"); return true;
 }
 return apply_consumable_item(s,it,dk,dk,i,out,cap);
}
static bool use_item_for(div_world_sim_t *s,uint32_t i,bool dk,char *out,size_t cap){return use_item_ex(s,i,dk,dk,out,cap);}
bool div_world_sim_use_item(div_world_sim_t *s,uint32_t i,char *out,size_t cap){
 return use_item_for(s,i,dk_controlled(s),out,cap);
}
static bool is_restoration_potion(const div_sim_item_t *it) {
    return it && it->qty > 0 && it->kind == DIV_ITEM_POTION_HP && !strcmp(it->name, "Restoration Potion");
}
/* Hotkey 1 restores HP (normal HP potions first, then Restoration Potion);
 * hotkey 2 restores MP (normal MP potions first, then Restoration Potion).
 * Neither hotkey consumes a potion when its requested stat is already full. */
static bool use_potion_for(div_world_sim_t *s, uint32_t kind, bool dk, char *out, size_t cap) {
    if (!s || (dk && !s->dk_joined)) return false;
    if (kind != DIV_ITEM_POTION_HP && kind != DIV_ITEM_POTION_MP) return false;
    bool use_dk = dk && s->dk_joined;
    div_sim_hero_t *hero = use_dk ? &s->dk_hero : &s->hero;
    bool need = (kind == DIV_ITEM_POTION_HP) ? (hero->hp < hero->max_hp) : (hero->mp < hero->max_mp);
    if (use_dk) {
        for (uint32_t i = 0; i < s->dk_item_count && i < DIV_SIM_MAX_ITEMS; i++) {
            div_sim_item_t *it = &s->dk_items[i];
            if (it->qty > 0 && it->kind == kind && !is_restoration_potion(it)) {
                if (!need) { msg(out, cap, "Cannot use item"); return false; }
                return apply_consumable_item(s, it, true, true, i, out, cap);
            }
        }
    }
    for (uint32_t i = 0; i < hero_total_items(s); i++) {
        div_sim_item_t *it = hero_item_at(s, i);
        if (it && it->qty > 0 && it->kind == kind && !is_restoration_potion(it)) {
            if (!need) { msg(out, cap, "Cannot use item"); return false; }
            return apply_consumable_item(s, it, use_dk, false, i, out, cap);
        }
    }
    if (use_dk) {
        for (uint32_t i = 0; i < s->dk_item_count && i < DIV_SIM_MAX_ITEMS; i++) {
            div_sim_item_t *it = &s->dk_items[i];
            if (is_restoration_potion(it)) {
                if (!need) { msg(out, cap, "Cannot use item"); return false; }
                return apply_consumable_item(s, it, true, true, i, out, cap);
            }
        }
    }
    for (uint32_t i = 0; i < hero_total_items(s); i++) {
        div_sim_item_t *it = hero_item_at(s, i);
        if (is_restoration_potion(it)) {
            if (!need) { msg(out, cap, "Cannot use item"); return false; }
            return apply_consumable_item(s, it, use_dk, false, i, out, cap);
        }
    }
    msg(out, cap, "No potion available");
    return false;
}
bool div_world_sim_use_potion(div_world_sim_t *s,uint32_t kind,char *out,size_t cap){
 if(!s) return false;
 return use_potion_for(s,kind,dk_controlled(s),out,cap);
}
bool div_world_sim_has_potion(const div_world_sim_t *s,uint32_t kind){
 if(!s || (kind!=DIV_ITEM_POTION_HP && kind!=DIV_ITEM_POTION_MP)) return false;
 if(dk_controlled(s)) for(uint32_t i=0;i<s->dk_item_count && i<DIV_SIM_MAX_ITEMS;i++)
  if(s->dk_items[i].qty>0 && (s->dk_items[i].kind==kind || is_restoration_potion(&s->dk_items[i]))) return true;
 for(uint32_t i=0;i<hero_total_items(s);i++) {
  const div_sim_item_t *it=hero_item_at_const(s,i);
  if(!it) continue;
  if(it->qty>0 && (it->kind==kind || is_restoration_potion(it))) return true;
 }
 return false;
}
static bool launch_for(div_world_sim_t *s, bool dk, uint32_t kind, int damage)
{
    div_sim_proj_t *p = NULL;
    for (unsigned i = 0; i < DIV_SIM_MAX_PROJ; ++i) {
        if (!s->projs[i].active) {
            p = &s->projs[i];
            break;
        }
    }
    if (!p) return false;
    party_position_t active = party_position(s, dk);
    double x = *active.x, y = *active.y;
    div_sim_entity_t *e = nearest_for(s, dk);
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
static bool cast_fireball_ex(div_world_sim_t *s,div_story_runtime_t *story,bool pos_dk,bool pool_dk,char *out,size_t cap){(void)story;if(!s){msg(out,cap,"Not enough mana");return false;}div_sim_hero_t *hero=pool_dk?&s->dk_hero:&s->hero;if(hero->mp<15){msg(out,cap,"Not enough mana");return false;}if(!launch_for(s,pos_dk,DIV_PROJ_FIREBALL,28)){msg(out,cap,"Too many projectiles");return false;}hero->mp-=15;msg(out,cap,"Fireball");return true;}
static bool cast_fireball_for(div_world_sim_t *s,div_story_runtime_t *story,bool dk,char *out,size_t cap){return cast_fireball_ex(s,story,dk,dk,out,cap);}
static bool cast_heal_ex(div_world_sim_t *s,bool pos_dk,bool pool_dk,char *out,size_t cap){if(!s){msg(out,cap,"Cannot heal");return false;}div_sim_hero_t *hero=pool_dk?&s->dk_hero:&s->hero;if(hero->max_hp<=0||hero->hp<0||hero->hp>=hero->max_hp||hero->mp<12){msg(out,cap,"Cannot heal");return false;}hero->mp-=12;int32_t heal=40;if(heal>hero->max_hp-hero->hp)hero->hp=hero->max_hp;else hero->hp+=heal;sync_bd_soulforge(s,pool_dk);party_position_t pos=party_position(s,pos_dk);div_world_sim_spawn_fx(s,DIV_FX_HEAL,*pos.x,*pos.y,0x50e080u,0.5f);msg(out,cap,"Healed");return true;}
static bool cast_heal_for(div_world_sim_t *s,bool dk,char *out,size_t cap){return cast_heal_ex(s,dk,dk,out,cap);}
bool div_world_sim_cast_fireball(div_world_sim_t *s,div_story_runtime_t *story,char *out,size_t cap){return cast_fireball_for(s,story,s && dk_controlled(s),out,cap);}
bool div_world_sim_cast_heal(div_world_sim_t *s,char *out,size_t cap){return cast_heal_for(s,s && dk_controlled(s),out,cap);}
static bool use_pyramid_for(div_world_sim_t *s, bool dk, char *out, size_t cap)
{
    if (!s) return false;
    if (!party_has_item_kind(s, DIV_ITEM_PYRAMID)) { msg(out, cap, "No pyramid"); return false; }
    if (s->pyramid_placed && s->pyr_placed[0] && s->pyr_map[0] != s->current_map_or_act) {
        msg(out, cap, "Pyramid is on another map"); return false;
    }
    party_position_t active = party_position(s, dk);
    if (!s->pyramid_placed) {
        s->pyramid_x = *active.x;
        s->pyramid_y = *active.y;
        s->pyramid_placed = true;
        s->pyr_placed[0]=true; s->pyr_x[0]=s->pyramid_x; s->pyr_y[0]=s->pyramid_y; s->pyr_map[0]=s->current_map_or_act;
        msg(out, cap, "Pyramid placed");
        return true;
    }
    *active.x = s->pyramid_x;
    *active.y = s->pyramid_y;
    if (s->retail_world_active) { int32_t xq=0,yq=0; (void)div_ada_rules_warp_to_pyramid(dk?3u:1u,2u,&xq,&yq); }
    s->pyr_placed[0]=s->pyramid_placed; s->pyr_x[0]=s->pyramid_x; s->pyr_y[0]=s->pyramid_y; s->pyr_map[0]=s->current_map_or_act;
    if (s->dk_joined) {
        party_position_t companion = party_position(s, !dk);
        *companion.x = *active.x + (dk ? 32 : -32);
        *companion.y = *active.y;
    }
    s->path_len = s->path_idx = 0;
    s->target_entity_id = 0u;
    msg(out, cap, "Warped to pyramid");
    return true;
}
bool div_world_sim_use_pyramid(div_world_sim_t *s, char *out, size_t cap)
{
    return use_pyramid_for(s, s && dk_controlled(s), out, cap);
}
bool div_world_sim_drop_pyramid_at(div_world_sim_t *s, uint32_t stone, double x, double y, char *out, size_t cap) {
 if (!s || stone>=2u || !isfinite(x) || !isfinite(y)) return false;
 s->pyr_placed[stone]=true; s->pyr_x[stone]=x; s->pyr_y[stone]=y; s->pyr_map[stone]=s->current_map_or_act;
 if (!stone) { s->pyramid_placed=true; s->pyramid_x=x; s->pyramid_y=y; }
 msg(out,cap,"Pyramid placed"); return true;
}
bool div_world_sim_pickup_pyramid(div_world_sim_t *s, uint32_t stone, char *out, size_t cap) {
 if (!s || stone>=2u || !s->pyr_placed[stone]) return false;
 s->pyr_placed[stone]=false; if (!stone) s->pyramid_placed=false;
 msg(out,cap,"Pyramid picked up"); return true;
}
bool div_world_sim_identify_item(div_world_sim_t *s, uint32_t idx, char *out, size_t cap) {
 if (!s || idx>=div_world_sim_total_items(s)) return false;
 div_sim_item_t *it=div_world_sim_item_at(s,idx); if (!it || it->qty<=0) return false;
 div_sim_item_ext_t *ext=dk_controlled(s)?&s->dk_item_ext[idx]:&s->item_ext[idx];
 ext->unidentified=false; msg(out,cap,"Item identified"); return true;
}
bool div_world_sim_equip_doll(div_world_sim_t *s, uint32_t idx, char *out, size_t cap) {
 if (!s || !s->is_bd || idx>=div_world_sim_total_items(s)) return false;
 div_sim_item_t *it=div_world_sim_item_at(s,idx);
 if (!it || it->qty<=0 || it->equipped || (it->kind!=DIV_ITEM_WEAPON && it->kind!=DIV_ITEM_ARMOR)) return false;
 unsigned slot=it->kind==DIV_ITEM_WEAPON?0u:1u;
 bool dk=dk_controlled(s), occupied=s->doll_equip[slot][0]!=0;
 uint32_t old_kind=slot==0u?DIV_ITEM_WEAPON:DIV_ITEM_ARMOR;
 int32_t old_power=slot==0u?s->doll_atk:s->doll_def;
 if (occupied && it->qty>1 && !add_item_ex_for(s,old_kind,s->doll_equip[slot],1,0,(uint8_t)slot,old_power,0,1,dk,true)) { msg(out,cap,"Inventory full"); return false; }
 div_sim_item_t new_item=*it;
 div_sim_item_ext_t *ext=dk?&s->dk_item_ext[idx]:&s->item_ext[idx];
 div_sim_item_ext_t new_ext=*ext;
 if (occupied && it->qty==1 && s->doll_items[slot].qty>0) {
  div_sim_item_t old_item=s->doll_items[slot]; div_sim_item_ext_t old_ext=s->doll_item_ext[slot];
  new_item.qty=1; new_item.equipped=false; s->doll_items[slot]=new_item; s->doll_item_ext[slot]=new_ext;
  drop_queued_item_slot(s,dk_controlled(s),idx);
  uint32_t slot_id=it->id; *it=old_item; it->id=slot_id; *ext=old_ext;
 } else {
 --it->qty;
 if (it->qty<=0) drop_queued_item_slot(s,dk_controlled(s),idx);
 if (occupied) {
  uint32_t count=dk?s->dk_item_count:hero_total_items(s), restore=0;
  while(restore<count) { div_sim_item_t *candidate=dk?&s->dk_items[restore]:hero_item_at(s,restore); if(!candidate->equipped && candidate->qty<=0) break; ++restore; }
  (void)add_item_ex_for(s,old_kind,s->doll_equip[slot],1,0,(uint8_t)slot,old_power,0,1,dk,false);
  if(s->doll_items[slot].qty>0) {
   div_sim_item_t *restored=dk?&s->dk_items[restore]:hero_item_at(s,restore);
   uint32_t id=restored->id; *restored=s->doll_items[slot]; restored->id=id;
   if(dk) s->dk_item_ext[restore]=s->doll_item_ext[slot]; else s->item_ext[restore]=s->doll_item_ext[slot];
  }
 }
 new_item.qty=1; new_item.equipped=false; s->doll_items[slot]=new_item; s->doll_item_ext[slot]=new_ext;
 }
 snprintf(s->doll_equip[slot],sizeof s->doll_equip[slot],"%s",new_item.name);
 if(slot==0u) s->doll_atk=new_item.power; else s->doll_def=new_item.power;
 msg(out,cap,"Doll equipped"); return true;
}
bool div_world_sim_select_merchant(div_world_sim_t *s, uint64_t key, const char *name) {
 (void)name; if (!s) return false;
 if (s->merchant_count && s->active_merchant_slot<s->merchant_count) { div_sim_merchant_t *old=&s->merchants[s->active_merchant_slot]; old->item_count=s->merchant_item_count; memcpy(old->items,s->merchant_items,sizeof old->items); memcpy(s->merchants_item_ext[s->active_merchant_slot],s->merchant_item_ext,sizeof s->merchant_item_ext); }
 uint32_t i=0; while(i<s->merchant_count && s->merchants[i].merchant_key!=key) ++i;
 if(i==s->merchant_count) { if(i>=DIV_SIM_MAX_MERCHANTS) return false; div_sim_merchant_t *m=&s->merchants[i]; memset(m,0,sizeof *m); memset(s->merchants_item_ext[i],0,sizeof s->merchants_item_ext[i]); m->merchant_key=key; m->gold=1000; init_default_merchant_stock(m->items, &m->item_count); ++s->merchant_count; }
 s->active_merchant_slot=i; s->merchant_item_count=s->merchants[i].item_count; memcpy(s->merchant_items,s->merchants[i].items,sizeof s->merchant_items); memcpy(s->merchant_item_ext,s->merchants_item_ext[i],sizeof s->merchant_item_ext); return true;
}
bool div_world_sim_cast_at_scene(div_world_sim_t *s, div_world_scene_t *scene, div_story_runtime_t *story, uint32_t skill_id, double x, double y, char *out, size_t cap) {
 if (!s || !isfinite(x) || !isfinite(y)) return false;
 party_position_t active=party_position(s,dk_controlled(s));
 if (dist(*active.x,*active.y,x,y)>420.0) { msg(out,cap,"Out of range"); return false; }
 div_sim_entity_t *chosen=NULL; double best=96.0;
 for(uint32_t i=0;i<s->entity_count;++i) { div_sim_entity_t *e=&s->entities[i]; if(e->kind==DIV_ENT_ENEMY && e->alive && dist(*active.x,*active.y,e->x,e->y)<=420.0) { double d=dist(x,y,e->x,e->y); if(d<=best) { best=d; chosen=e; } } }
 if(skill_id<DIV_SIM_MAX_SKILLS && s->retail_skill_names[skill_id][0]) {
  bool dk=dk_controlled(s); uint8_t *levels=dk?s->dk_skill_levels:s->skill_levels; float *cd=dk?s->dk_skill_cds:s->skill_cds;
  if(!levels[skill_id] || cd[skill_id]>0.0f) { msg(out,cap,!levels[skill_id]?"Skill not learned":"Skill on cooldown"); return false; }
  bool matched; bool result=named_skill(s,skill_id,story,chosen,x,y,scene,out,cap,&matched);
  if(matched) return result;
 }
 return use_skill_target(s,skill_id,story,chosen,scene,out,cap,false);
}
bool div_world_sim_cast_at(div_world_sim_t *s, div_story_runtime_t *story, uint32_t skill_id, double x, double y, char *out, size_t cap) {
 return div_world_sim_cast_at_scene(s,NULL,story,skill_id,x,y,out,cap);
}

static bool throw_barrel_for(div_world_sim_t *s, bool dk, char *out, size_t cap)
{
    if (!s) return false;
    party_position_t active = party_position(s, dk);
    div_sim_entity_t *barrel = NULL;
    double closest = 200.0;
    for (uint32_t i = 0; i < s->entity_count; ++i) {
        div_sim_entity_t *e = &s->entities[i];
        double d = dist(*active.x, *active.y, e->x, e->y);
        if (e->kind == DIV_ENT_BARREL && e->alive && d <= closest) { barrel = e; closest = d; }
    }
    if (!barrel) { msg(out, cap, "No barrel in range"); return false; }
    if (!launch_for(s, dk, DIV_PROJ_BARREL, 32)) { msg(out, cap, "Cannot throw barrel"); return false; }
    barrel->alive = false;
    msg(out, cap, "Barrel thrown");
    return true;
}
bool div_world_sim_throw_barrel(div_world_sim_t *s, char *out, size_t cap)
{
    return throw_barrel_for(s, s && dk_controlled(s), out, cap);
}
static bool interact_entity_for(div_world_sim_t *s,div_story_runtime_t *story,uint32_t id,bool dk,bool *dialog,uint32_t *npc,char *out,size_t cap){(void)story;if(dialog)*dialog=false;if(npc)*npc=0;if(!s)return false;div_sim_entity_t *e=entity(s,id);if(!e)return false;if(!e->alive && (e->kind==DIV_ENT_NPC || e->kind==DIV_ENT_PORTAL || e->kind==DIV_ENT_LEVER || e->kind==DIV_ENT_SWITCH))return false;if(s->retail_world_active && (e->kind==DIV_ENT_CHEST || e->kind==DIV_ENT_LOOT) && !e->looted && (s->loot_treasure || s->loot_itemgen)) { char name[96]; uint32_t kind, old_rng=s->rng_state; int32_t value,power; uint8_t slot; if(div_world_sim_generate_loot(s,s->loot_treasure,s->loot_itemgen,dk?s->dk_hero.level:s->hero.level,name,sizeof name,&kind,&value,&power,&slot)) { if(!add_item_ex_for(s,kind,name,1,value,slot,power,0,1,dk,true)) { s->rng_state=old_rng; msg(out,cap,"Inventory full"); return false; } if(e->kind==DIV_ENT_CHEST && e->lock_level && !lockpick_for(s,id,dk,out,cap)) { s->rng_state=old_rng; return false; } if(!add_item_ex_for(s,kind,name,1,value,slot,power,0,1,dk,false)) { s->rng_state=old_rng; msg(out,cap,"Inventory full"); return false; } e->looted=true; if(e->kind==DIV_ENT_CHEST) e->open=true; add_gold(s,e->gold_value>0?e->gold_value:(e->kind==DIV_ENT_LOOT?10:0)); msg(out,cap,e->kind==DIV_ENT_CHEST?"Chest opened":"Loot collected"); return true; } } switch(e->kind){case DIV_ENT_PORTAL:if(s->in_battlefield && !strcmp(e->name,"Next Floor Rift"))return div_world_sim_enter_battlefield(s,out,cap);if(s->in_battlefield && !strcmp(e->name,"BF Exit Rift"))return div_world_sim_exit_battlefield(s,out,cap);if(e->portal_target_map==UINT32_MAX){msg(out,cap,"Sealed passage");return true;}s->map_transition_pending=true;s->pending_target_map=e->portal_target_map;s->pending_target_tx=e->portal_tx;s->pending_target_ty=e->portal_ty;return true;case DIV_ENT_NPC:if(dialog)*dialog=true;if(npc)*npc=e->npc_index;msg(out,cap,"Talk");return true;case DIV_ENT_DOOR:if(!e->alive){msg(out,cap,"Door destroyed");return false;}if(!e->open && e->lock_level>0u){if(!lockpick_for(s,id,dk,out,cap))return false;msg(out,cap,"Door unlocked and opened");return true;}e->open=!e->open;msg(out,cap,e->open?"Door opened":"Door closed");return true;case DIV_ENT_CHEST:if(e->looted)return false;if(!add_item_ex_for(s,DIV_ITEM_POTION_HP,"Health Potion",1,0,0,0,0,1,dk,true)){msg(out,cap,"Inventory full");return false;}if(e->lock_level>0u && !lockpick_for(s,id,dk,out,cap))return false;if(!add_item_ex_for(s,DIV_ITEM_POTION_HP,"Health Potion",1,0,0,0,0,1,dk,false)){msg(out,cap,"Inventory full");return false;}e->open=e->looted=true;add_gold(s,e->gold_value);msg(out,cap,"Chest opened");return true;case DIV_ENT_LEVER: return pull_lever(s,e,out,cap);case DIV_ENT_SWITCH:{if(e->open){msg(out,cap,"Switch already triggered");return false;}if (s->entity_count >= DIV_SIM_MAX_ENTITIES) { msg(out, cap, "Area full"); return false; }e->open=true;double sx=e->x+40.0,sy=e->y+24.0;add_entity(s,DIV_ENT_CHEST,"Secret Stash",sx,sy,0,0,0,0,120,0);div_world_sim_spawn_fx(s,DIV_FX_SPARK,sx,sy,0xffe060u,0.6f);div_world_sim_add_popup(s,sx,sy-24.0,0xffe060u,"SECRET REVEALED!");msg(out,cap,"Secret switch triggered: stash revealed");return true;}case DIV_ENT_TRAP:{if(!e->alive)return false;e->alive=false;add_xp(s,15);div_world_sim_spawn_fx(s,DIV_FX_SPARK,e->x,e->y,0x90e090u,0.4f);msg(out,cap,"Trap disarmed");return true;}case DIV_ENT_LOOT:if(e->looted)return false;if(!add_item_ex_for(s,e->world_instance_id?DIV_ITEM_MISC:DIV_ITEM_POTION_HP,e->world_instance_id?"Trinket":"Health Potion",1,e->world_instance_id?5:0,0,0,0,1,dk,false)){msg(out,cap,"Inventory full");return false;}e->looted=true;int32_t gold=e->gold_value>0?e->gold_value:10;add_gold(s,gold);msg(out,cap,"Loot collected");return true;default:return false;}}
bool div_world_sim_interact_entity(div_world_sim_t *s,div_story_runtime_t *story,uint32_t id,bool *dialog,uint32_t *npc,char *out,size_t cap){
 return interact_entity_for(s,story,id,dk_controlled(s),dialog,npc,out,cap);
}
bool div_world_sim_allocate_stat(div_world_sim_t *s,uint32_t i){if(!s)return false;bool dk=dk_controlled(s);div_sim_hero_t *hero=dk?&s->dk_hero:&s->hero;if(hero->stat_points<=0||i>3)return false;if(i==0){if(hero->str>=100000||hero->base_atk>100000-2)return false;++hero->str;hero->base_atk+=2;}else if(i==1){if(hero->agi>=100000||hero->base_def>100000-1)return false;++hero->agi;hero->base_def+=1;}else if(i==2){if(hero->intel>=100000||hero->max_mp>1000000-8)return false;++hero->intel;hero->max_mp+=8;hero->mp=(int64_t)hero->mp+8>hero->max_mp?hero->max_mp:hero->mp+8;}else{if(hero->con>=100000||hero->max_hp>1000000-12)return false;++hero->con;hero->max_hp+=12;hero->hp=(int64_t)hero->hp+12>hero->max_hp?hero->max_hp:hero->hp+12;sync_bd_soulforge(s,dk);}--hero->stat_points;div_world_sim_recalc_stats(s);return true;}
bool div_world_sim_set_party_active(div_world_sim_t *s, uint32_t next)
{
    if (!s) return false;
    uint32_t clamped = (s->dk_joined && next != 0u) ? 1u : 0u;
    if (s->party_active == clamped) return false;
    s->party_active = clamped;
    s->path_len = s->path_idx = 0u;
    s->target_entity_id = 0u;
    s->cmd_queue_len = 0u;
    s->queued_cmd = DIV_CMD_NONE;
    s->queued_entity_id = 0u;
    s->queued_x = s->queued_y = 0.0;
    return true;
}
void div_world_sim_queue_cmd(div_world_sim_t *s,uint32_t cmd,uint32_t id,double x,double y){
 if(!s)return;
 if(cmd==DIV_CMD_NONE){s->cmd_queue_len=0;s->queued_cmd=DIV_CMD_NONE;s->queued_entity_id=0;s->queued_x=s->queued_y=0;return;}
 if(s->cmd_queue_len>=DIV_SIM_MAX_CMD_QUEUE)return;
 if((cmd==DIV_CMD_ATTACK || cmd==DIV_CMD_INTERACT) && id==0u)return;
 if(cmd==DIV_CMD_USE_ITEM) {
  const div_sim_item_t *it=div_world_sim_item_at(s,id);
  if(!it || it->qty<=0)return;
 }
 if(cmd!=DIV_CMD_MOVE) x = 0.0;
 s->cmd_queue[s->cmd_queue_len++]=(div_sim_cmd_t){cmd,id,x,y};
 s->queued_cmd=s->cmd_queue[0].cmd; s->queued_entity_id=s->cmd_queue[0].entity_id; s->queued_x=s->cmd_queue[0].x; s->queued_y=s->cmd_queue[0].y;
}
void div_world_sim_apply_enemy_damage(div_world_sim_t *s,div_story_runtime_t *story,div_sim_entity_t *e,int32_t dmg){if(!s||!e||e->kind!=DIV_ENT_ENEMY||!e->alive||dmg<=0)return;char buf[32];snprintf(buf,sizeof buf,"-%d",dmg);div_world_sim_add_popup(s,e->x,e->y,0xff5555,buf);e->hp=dmg>=e->hp?0:e->hp-dmg;if(e->hp)return;e->alive=false;
 if (s->target_entity_id != 0u && s->target_entity_id == e->id) {
     s->target_entity_id = 0u;
     s->path_len = s->path_idx = 0u;
 }
 e->anim_state=DIV_ANIM_DIE;e->anim_timer=1.5f;s->kills++;add_xp(s,e->xp_value);add_gold(s,e->gold_value);
 char killed_name[40];
 memcpy(killed_name, e->name, sizeof killed_name);
 uint64_t killed_wid = e->world_instance_id;
 uint32_t killed_npc = e->npc_index;
 double loot_x = e->x, loot_y = e->y;
 if (s->killed_queue_len < DIV_SIM_MAX_KILLED_QUEUE) {
     div_sim_killed_ev_t *ev = &s->killed_queue[s->killed_queue_len++];
     *ev = (div_sim_killed_ev_t){.npc_index=killed_npc, .world_instance_id=killed_wid,
                                .x=(int32_t)loot_x, .y=(int32_t)loot_y};
     memcpy(ev->name, killed_name, sizeof ev->name);
 }
 if (s->entity_count>=DIV_SIM_MAX_ENTITIES) {
     party_position_t active=party_position(s,dk_controlled(s));
     uint32_t farthest=UINT32_MAX; double farthest_dist=-1;
     for (uint32_t i=0; i<s->entity_count; ++i) {
         div_sim_entity_t *candidate=&s->entities[i];
         if (candidate==e || candidate->npc_index!=UINT32_MAX || candidate->kind==DIV_ENT_LOOT) continue;
         double d=dist(*active.x,*active.y,candidate->x,candidate->y);
         if (d>farthest_dist) { farthest=i; farthest_dist=d; }
     }
     if (farthest!=UINT32_MAX) {
         if (record_instance_state(s,s->current_map_or_act,&s->entities[farthest])) {
             drop_entity_refs(s, s->entities[farthest].id);
             --s->entity_count;
             copy_entity_slot(s, farthest, s->entity_count);
         }
     }
 }
 add_entity(s,DIV_ENT_LOOT,"Loot Bag",loot_x,loot_y,0,0,0,0,0,0);
 if(s->is_bd && s->current_map_or_act<=1u && !strcmp(killed_name,"Imp Jailer")) {
     div_world_sim_add_item(s,DIV_ITEM_KEY,"Cell Escape Key",1,0);
     div_world_sim_add_popup(s,loot_x,loot_y-28,0xffe060u,"CELL KEY!");
 }
 if(s->in_battlefield){
     bool any_alive=false, has_rift=false;
     for(uint32_t bi=0;bi<s->entity_count;++bi){
         if(s->entities[bi].kind==DIV_ENT_ENEMY && s->entities[bi].alive) any_alive=true;
         if(s->entities[bi].kind==DIV_ENT_PORTAL && !strcmp(s->entities[bi].name,"Next Floor Rift")) has_rift=true;
     }
     if(!any_alive && !has_rift){
         add_entity(s,DIV_ENT_PORTAL,"Next Floor Rift",loot_x+36.0,loot_y,0,0,0,0,0,UINT32_MAX);
         div_world_sim_add_popup(s,loot_x+36.0,loot_y-28,0x60f0ffu,"NEXT FLOOR RIFT!");
     }
 }
 div_world_sim_spawn_fx(s,DIV_FX_SPARK,loot_x,loot_y,0xffd860u,0.5f);if(story)div_story_runtime_on_enemy_killed(story,killed_npc);}
static bool walk(div_world_sim_t *s,div_world_scene_t *scene,double x,double y){for(uint32_t i=0;i<s->entity_count;i++){div_sim_entity_t *e=&s->entities[i];if(e->kind==DIV_ENT_DOOR&&e->alive&&!e->open&&dist(x,y,e->x,e->y)<28.0)return false;}return !scene||div_world_scene_is_walkable(scene,(int64_t)x,(int64_t)y,s->is_bd);}
static bool check_dd1_game_over(div_world_sim_t *s) {
 if (s->is_bd || !s->dd1_game_over_enabled || s->hero.hp > 0) return false;
 s->hero.hp = 0;
 s->game_over = true;
 return true;
}
static void apply_party_dot(div_world_sim_t *s, bool dk, int32_t dot) {
 if (dot <= 0) return;
 int32_t *hp = dk ? &s->dk_hero.hp : &s->hero.hp;
 int32_t min_hp = (!s->is_bd && s->dd1_game_over_enabled) ? 0 : 1;
 *hp = *hp > dot ? *hp - dot : min_hp;
 if (s->is_bd && s->dk_joined) sync_bd_soulforge(s, dk);
 party_position_t pos = party_position(s, dk);
 if (dot == 3 || dot == 7) div_world_sim_spawn_fx(s,DIV_FX_POISON,*pos.x,*pos.y,0x60d040u,0.4f);
 if (dot >= 4) div_world_sim_spawn_fx(s,DIV_FX_FIRE,*pos.x,*pos.y,0xff7020u,0.4f);
}
void div_world_sim_tick(div_world_sim_t *s,div_world_scene_t *scene,div_story_runtime_t *story,float dt,double dx,double dy,bool *foot,bool *hit){
 if(foot){*foot=false;}if(hit){*hit=false;}if(!s||!isfinite(dt)||dt<=0)return;
 for(unsigned i=0;i<DIV_SIM_MAX_POPUPS;i++)if(s->popups[i].active){s->popups[i].ttl-=dt;s->popups[i].y-=20*dt;if(s->popups[i].ttl<=0)s->popups[i].active=false;}
 for(unsigned i=0;i<DIV_SIM_MAX_FX;i++)if(s->fx[i].active){s->fx[i].age+=dt;if(s->fx[i].age>=s->fx[i].max_age)s->fx[i].active=false;}
 if(s->paused || s->game_over || check_dd1_game_over(s))return;
 s->hero_ext.invisible_timer=fmaxf(0.0f,s->hero_ext.invisible_timer-dt);
 s->dk_ext.invisible_timer=fmaxf(0.0f,s->dk_ext.invisible_timer-dt);
 uint8_t prior_anim[DIV_SIM_MAX_ENTITIES]={0};
 for(uint32_t i=0;i<s->entity_count && i<DIV_SIM_MAX_ENTITIES;++i) prior_anim[i]=s->entities[i].anim_state;
 if(s->retail_world_active) { uint32_t cc=0; (void)div_ada_rules_tick_cc(1u,&cc); }
 for(uint32_t sk=0;sk<DIV_SIM_MAX_SKILLS;sk++) { if(s->skill_cds[sk]>0.0f) s->skill_cds[sk]=fmaxf(0.0f,s->skill_cds[sk]-dt); if(s->dk_skill_cds[sk]>0.0f) s->dk_skill_cds[sk]=fmaxf(0.0f,s->dk_skill_cds[sk]-dt); }
 if(s->haste_timer>0.0f) s->haste_timer=fmaxf(0.0f,s->haste_timer-dt);
 if(s->dk_haste_timer>0.0f) s->dk_haste_timer=fmaxf(0.0f,s->dk_haste_timer-dt);
 if(s->warcry_timer>0.0f){ s->warcry_timer=fmaxf(0.0f,s->warcry_timer-dt); if(s->warcry_timer<=0.0f) div_world_sim_recalc_stats(s); }
 if(s->dk_warcry_timer>0.0f){ s->dk_warcry_timer=fmaxf(0.0f,s->dk_warcry_timer-dt); if(s->dk_warcry_timer<=0.0f) div_world_sim_recalc_stats(s); }
 s->status_tick_accum += dt;
 bool do_dot = false;
 if(s->status_tick_accum >= 1.0f){ s->status_tick_accum -= 1.0f; do_dot = true; }
 int32_t dot;
 restore_legacy_status(&s->hero_status_mask, s->hero_status_timers, s->hero_status_timer);
 tick_status_mask(&s->hero_status_mask, s->hero_status_timers, dt, do_dot, &dot, s->retail_world_active ? s->hero_ext.resists : NULL);
 s->hero_status_timer = max_status_timer(s->hero_status_timers);
 apply_party_dot(s, false, dot);
 if (check_dd1_game_over(s)) return;
 uint8_t dk_status_mask = status_bits_from_timers(s->dk_status_timers);
 if (s->dk_joined) {
  tick_status_mask(&dk_status_mask, s->dk_status_timers, dt, do_dot, &dot, s->retail_world_active ? s->dk_ext.resists : NULL);
  apply_party_dot(s, true, dot);
 }
 bool dk_ctrl = dk_controlled(s);
 uint8_t active_status_mask = dk_ctrl ? dk_status_mask : s->hero_status_mask;
 bool hero_stunned = (active_status_mask & DIV_STATUS_STUN) != 0u;
 double old_x=s->x, old_y=s->y, old_dkx=s->dkx, old_dky=s->dky;
 if (s->attack_cd - dt <= 0.20f || s->hero_anim_state != DIV_ANIM_ATTACK) s->hero_anim_state=DIV_ANIM_IDLE;
 if ((dk_ctrl ? s->attack_cd : s->dk_attack_cd) <= 0.0f || s->dk_anim_state != DIV_ANIM_ATTACK) s->dk_anim_state=DIV_ANIM_IDLE;
 party_position_t active = party_position(s, dk_ctrl);
 double *ax = active.x, *ay = active.y;
 uint32_t budget = s->cmd_queue_len < DIV_SIM_MAX_CMD_QUEUE ? s->cmd_queue_len : DIV_SIM_MAX_CMD_QUEUE;
 for (uint32_t q = 0; q < budget && s->cmd_queue_len > 0u; ++q) {
     div_sim_cmd_t command = s->cmd_queue[0];
     uint32_t rem = --s->cmd_queue_len;
     if (rem) memmove(s->cmd_queue, s->cmd_queue + 1, rem * sizeof s->cmd_queue[0]);
     s->queued_cmd = rem ? s->cmd_queue[0].cmd : DIV_CMD_NONE;
     s->queued_entity_id = rem ? s->cmd_queue[0].entity_id : 0u;
     s->queued_x = rem ? s->cmd_queue[0].x : 0.0;
     s->queued_y = rem ? s->cmd_queue[0].y : 0.0;
     uint32_t cmd = command.cmd;
     bool cmd_pool_dk = dk_ctrl && !(command.x >= 1.5);
     if (cmd == DIV_CMD_MOVE) {
         s->target_entity_id = 0u;
         div_world_sim_find_path(s, scene, *ax, *ay, command.x, command.y);
     } else if (cmd == DIV_CMD_ATTACK) {
         s->target_entity_id = 0u;
         s->path_len = s->path_idx = 0u;
         div_sim_entity_t *queued_target = entity(s, command.entity_id);
         if (queued_target && queued_target->alive && queued_target->kind == DIV_ENT_ENEMY) {
             uint32_t plen = div_world_sim_find_path(s, scene, *ax, *ay, queued_target->x, queued_target->y);
             if (plen > 0u || dist(*ax, *ay, queued_target->x, queued_target->y) < 84.0)
                 s->target_entity_id = command.entity_id;
         }
     } else if (cmd == DIV_CMD_FIREBALL) (void)cast_fireball_ex(s, story, dk_ctrl, cmd_pool_dk, NULL, 0);
     else if (cmd == DIV_CMD_BARREL) (void)throw_barrel_for(s, dk_ctrl, NULL, 0);
     else if (cmd == DIV_CMD_HEAL) (void)cast_heal_ex(s, dk_ctrl, cmd_pool_dk, NULL, 0);
     else if (cmd == DIV_CMD_PYRAMID) (void)use_pyramid_for(s, dk_ctrl, NULL, 0);
     else if (cmd == DIV_CMD_USE_ITEM) {
         (void)use_item_ex(s, command.entity_id, dk_ctrl, cmd_pool_dk, NULL, 0);
     }
     else if (cmd == DIV_CMD_USE_POTION) (void)use_potion_for(s, command.entity_id, cmd_pool_dk, NULL, 0);
     else if (cmd == DIV_CMD_INTERACT) {
         bool dlg = false; uint32_t npc = 0; const div_sim_entity_t *ie = entity(s, command.entity_id);
         if ((command.x >= 0.5 || (ie && dist(*ax, *ay, ie->x, ie->y) <= 120.0)) && interact_entity_for(s, story, command.entity_id, cmd_pool_dk, &dlg, &npc, NULL, 0) && dlg) { s->pending_dialog = true; s->pending_dialog_npc = npc; }
     } else if (cmd == DIV_CMD_LOOT_ALL) {
         for (uint32_t i = 0; i < s->entity_count; ++i) {
             div_sim_entity_t *e = &s->entities[i];
             if ((e->kind == DIV_ENT_LOOT || e->kind == DIV_ENT_CHEST) && !e->looted && dist(*ax, *ay, e->x, e->y) <= 200.0)
                 (void)interact_entity_for(s, story, e->id, cmd_pool_dk, NULL, NULL, NULL, 0);
         }
     }
 }
 s->attack_cd -= dt; s->dk_attack_cd -= dt; s->anim_time += dt;
 double speed_mul = (active_status_mask & DIV_STATUS_FREEZE) ? 0.5 : 1.0;
 div_sim_hero_t *runner=dk_ctrl?&s->dk_hero:&s->hero;
 div_sim_hero_ext_t *runner_ext=dk_ctrl?&s->dk_ext:&s->hero_ext;
 runner_ext->running=(uint8_t)(s->shift_run && runner->stamina>0 && (dx!=0.0 || dy!=0.0 || s->path_idx<s->path_len));
 double *stamina_accum = dk_ctrl ? &s->dk_stamina_accum : &s->hero_stamina_accum;
 if(runner_ext->running && !hero_stunned) speed_mul*=1.35;
 if ((dk_ctrl ? s->dk_haste_timer : s->haste_timer) > 0.0f) speed_mul *= 1.35;
 if (div_world_sim_carry_weight(s) > div_world_sim_max_carry_weight(s)) speed_mul *= 0.65;
 double step = 150.0 * speed_mul * dt;
 double length = hero_stunned ? 0.0 : hypot(dx, dy);
 if (!isfinite(length)) length = 0.0;
 bool moved_any = false;
 if (length > 0) {
     dx /= length; dy /= length;
     double nx = *ax + dx * step, ny = *ay + dy * step;
     if (walk(s, scene, nx, ny)) { *ax = nx; *ay = ny; moved_any = true; }
     *active.yaw = (float)atan2(dy, dx);
     s->path_len = s->path_idx = 0;
 } else if (!hero_stunned && s->path_idx < s->path_len) {
     double vx = s->path_x[s->path_idx] - *ax, vy = s->path_y[s->path_idx] - *ay;
     double d = hypot(vx, vy);
     if (d <= step) { if (walk(s, scene, s->path_x[s->path_idx], s->path_y[s->path_idx])) { *ax = s->path_x[s->path_idx]; *ay = s->path_y[s->path_idx]; ++s->path_idx; moved_any = true; } else { s->path_len = s->path_idx = 0u; } }
     else if (d > 0.0) { double nx = *ax + vx / d * step, ny = *ay + vy / d * step; if (walk(s, scene, nx, ny)) { *ax = nx; *ay = ny; moved_any = true; } else { s->path_len = s->path_idx = 0u; } }
     if (d > 0.0) *active.yaw = (float)atan2(vy, vx);
 }
 if(runner_ext->running && moved_any) {
     if (*stamina_accum > 0.0) *stamina_accum = 0.0;
     *stamina_accum -= (double)dt * 10.0;
     if (-*stamina_accum >= runner->stamina) { runner->stamina = 0; *stamina_accum = 0.0; }
     else { int drain = (int)-*stamina_accum; runner->stamina -= drain; *stamina_accum += drain; }
 } else if(!moved_any && dx==0.0 && dy==0.0 && s->path_idx>=s->path_len && runner_ext->max_stamina>runner->stamina) {
     if (*stamina_accum < 0.0) *stamina_accum = 0.0;
     *stamina_accum += (double)dt * 5.0;
     if (*stamina_accum >= (double)runner_ext->max_stamina - runner->stamina) { runner->stamina = runner_ext->max_stamina; *stamina_accum = 0.0; }
     else { int regen = (int)*stamina_accum; runner->stamina += regen; *stamina_accum -= regen; }
 }
 if (!moved_any) runner_ext->running = 0u;
 if (moved_any) { s->footstep_timer -= dt; if (s->footstep_timer <= 0) { if (foot) *foot = true; s->footstep_timer = 0.35f; } }
 if (s->dk_joined) {
     party_position_t companion = party_position(s, !dk_ctrl);
     double d = dist(*companion.x, *companion.y, *ax, *ay);
     if (d > 48) {
         double n = fmin(130 * dt, d - 48);
         double vx = (*ax - *companion.x) / d, vy = (*ay - *companion.y) / d;
         double nx = *companion.x + vx * n, ny = *companion.y + vy * n;
         if (walk(s, scene, nx, ny)) { *companion.x = nx; *companion.y = ny; }
         *companion.yaw = (float)atan2(vy, vx);
     }
 }
 if(s->dk_joined && !dk_ctrl && !(dk_status_mask & DIV_STATUS_STUN) && s->dk_stance!=DIV_DK_STANCE_PASSIVE) {
  div_sim_entity_t *foe=NULL; double closest=96.0;
  for(uint32_t i=0;i<s->entity_count;++i) {
   div_sim_entity_t *e=&s->entities[i]; double d=dist(s->dkx,s->dky,e->x,e->y);
   if(e->kind==DIV_ENT_ENEMY && e->alive && (s->dk_stance==DIV_DK_STANCE_AGGRESSIVE || e->aggro) && d<=closest) { foe=e; closest=d; }
  }
  if(foe && dist(s->dkx,s->dky,foe->x,foe->y)<=96.0 && s->dk_attack_cd<=0.0f) {
   s->dk_yaw = (float)atan2(foe->y - s->dky, foe->x - s->dkx);
   s->dk_dir8 = div_world_sim_dir8_from_vec(foe->x - s->dkx, foe->y - s->dky);
   div_world_sim_apply_enemy_damage(s,story,foe,s->dk_hero.atk);
   s->dk_attack_cd=1.0f;
   s->dk_anim_state=DIV_ANIM_ATTACK;
  }
 }
 div_sim_entity_t *target = entity(s, s->target_entity_id);
 div_sim_hero_ext_t *att_ext=dk_ctrl?&s->dk_ext:&s->hero_ext;
 bool bow=s->retail_world_active && (att_ext->weapon_class==DIV_WPN_BOW || att_ext->weapon_class==DIV_WPN_CROSSBOW);
 if (!hero_stunned && target && target->alive && target->kind == DIV_ENT_ENEMY && dist(*ax, *ay, target->x, target->y) < (bow?320.0:84.0) && s->attack_cd <= 0) {
     uint8_t atk_dir=div_world_sim_dir8_from_vec(target->x-*ax,target->y-*ay);
     *active.yaw=(float)atan2(target->y-*ay,target->x-*ax);
     int32_t damage=dk_ctrl?s->dk_hero.atk:s->hero.atk;
     bool connects=true;
     if(s->retail_world_active) {
         int64_t chance=50+(int64_t)att_ext->offense-s->ent_ext[target-s->entities].defense;
         if(chance<15) chance=15;
         if(chance>95) chance=95;
         s->rng_state=s->rng_state*1664525u+1013904223u; connects=(s->rng_state>>16)%100u<(uint32_t)chance;
         if(connects && att_ext->min_dmg<att_ext->max_dmg) { uint64_t span=(uint64_t)((int64_t)att_ext->max_dmg-att_ext->min_dmg)+1u; s->rng_state=s->rng_state*1664525u+1013904223u; damage=(int32_t)((int64_t)att_ext->min_dmg+s->rng_state%span); }
         if(connects) { s->rng_state=s->rng_state*1664525u+1013904223u; if((int32_t)((s->rng_state>>16)%100u)<att_ext->crit_chance) { int64_t crit=(int64_t)damage*3/2; damage=crit>INT32_MAX?INT32_MAX:(int32_t)crit; div_world_sim_add_popup(s,target->x,target->y-20,0xffe060u,"CRIT!"); } }
     }
     if(!connects) { div_world_sim_add_popup(s,target->x,target->y,0xffffffu,"MISS"); div_world_sim_log(s,"Attack missed"); }
     else if(bow) { for(unsigned pi=0;pi<DIV_SIM_MAX_PROJ;++pi) if(!s->projs[pi].active) { double d=dist(*ax,*ay,target->x,target->y); if(d<0.001) d=1.0; s->projs[pi]=(div_sim_proj_t){.active=true,.kind=DIV_PROJ_ARROW,.x=*ax,.y=*ay,.vx=(target->x-*ax)/d*400,.vy=(target->y-*ay)/d*400,.tx=target->x,.ty=target->y,.damage=damage,.ttl=3.0f,.target_id=target->id}; break; } }
     else { div_world_sim_spawn_fx(s, DIV_FX_HIT, target->x, target->y, 0xffe080u, 0.25f); div_world_sim_apply_enemy_damage(s, story, target, damage); }
     uint32_t wcount = dk_ctrl ? (s->dk_item_count < DIV_SIM_MAX_ITEMS ? s->dk_item_count : DIV_SIM_MAX_ITEMS) : hero_total_items(s);
     for (uint32_t wi = 0; wi < wcount; ++wi) {
         div_sim_item_t *w = dk_ctrl ? &s->dk_items[wi] : hero_item_at(s, wi);
         if (w->qty > 0 && w->equipped && w->kind == DIV_ITEM_WEAPON && w->durability > 0) { --w->durability; if (w->durability == 0) div_world_sim_recalc_stats(s); break; }
     }
     s->attack_cd = 0.55f;
     if (dk_ctrl) { s->dk_anim_state=DIV_ANIM_ATTACK; s->dk_dir8=atk_dir; }
     else { s->hero_anim_state=DIV_ANIM_ATTACK; s->hero_dir8=atk_dir; }
     if (hit) *hit = true;
 }
 /* BD Summoning Doll autonomous ally AI */
 if (s->is_bd && s->doll_active && s->doll_hp > 0) {
     double dd = dist(s->doll_x, s->doll_y, *ax, *ay);
     if (dd > 64.0) {
         double st = fmin(125.0 * dt, dd - 64.0);
         double nx = s->doll_x + (*ax - s->doll_x) / dd * st, ny = s->doll_y + (*ay - s->doll_y) / dd * st;
         if (walk(s, scene, nx, ny)) { s->doll_x = nx; s->doll_y = ny; }
     }
     s->doll_attack_cd -= dt;
     if (s->doll_attack_cd <= 0.0f) {
         div_sim_entity_t *dtgt = NULL;
         double closest = 0.0;
         for (uint32_t i = 0; i < s->entity_count; ++i) {
             div_sim_entity_t *candidate = &s->entities[i];
             if (candidate->kind != DIV_ENT_ENEMY || !candidate->alive) continue;
             double d = dist(s->doll_x, s->doll_y, candidate->x, candidate->y);
             if (!dtgt || d < closest) { dtgt = candidate; closest = d; }
         }
         double range = (s->doll_class==DIV_DOLL_MAGE || s->doll_class==DIV_DOLL_RANGER) ? 240.0 : 120.0;
         if (dtgt && dist(s->doll_x, s->doll_y, dtgt->x, dtgt->y) < range) {
             int64_t doll_level = s->hero.level;
             if (s->dk_joined && s->dk_hero.level > doll_level) doll_level = s->dk_hero.level;
             if (doll_level < 1) doll_level = 1;
             int64_t damage = 6 + doll_level * 2 + s->doll_atk + (s->doll_class==DIV_DOLL_ROGUE ? 5 : 0);
             int32_t d_dmg = damage > INT32_MAX ? INT32_MAX : damage < 0 ? 0 : (int32_t)damage;
             div_world_sim_apply_enemy_damage(s, story, dtgt, d_dmg);
             uint32_t fx_rgb = s->doll_class==DIV_DOLL_MAGE ? 0xff7020u : (s->doll_class==DIV_DOLL_RANGER ? 0x80e060u : (s->doll_class==DIV_DOLL_ROGUE ? 0xd060ffu : 0xc080ffu));
             div_world_sim_spawn_fx(s, s->doll_class==DIV_DOLL_MAGE ? DIV_FX_FIRE : DIV_FX_SPARK, dtgt->x, dtgt->y, fx_rgb, 0.3f);
             s->doll_attack_cd = (s->doll_class==DIV_DOLL_ROGUE) ? 0.7f : 1.1f;
         }
     }
 }
 for(unsigned i=0;i<DIV_SIM_MAX_PROJ;i++){
  div_sim_proj_t *p=&s->projs[i]; if(!p->active) continue;
  double ox=p->x,oy=p->y; p->x+=p->vx*dt; p->y+=p->vy*dt; p->ttl-=dt;
  if(p->from_enemy){
   if(dist(p->x,p->y,*ax,*ay)<28.0){
    int dmg = p->damage - (dk_ctrl ? s->dk_hero.def : s->hero.def) / 2; if(dmg < 1) dmg = 1;
    if(s->retail_world_active && p->kind==DIV_PROJ_FIREBALL) dmg=resist_damage(dmg,(dk_ctrl ? s->dk_ext.resists : s->hero_ext.resists)[0]);
    if(dmg>0 && s->doll_active && s->doll_def>0) dmg=dmg>s->doll_def?dmg-s->doll_def:1;
    if (s->is_bd && s->dk_joined) {
     apply_bd_soulforge_damage(s, dk_ctrl, dmg);
    } else {
     int32_t *victim_hp = dk_ctrl ? &s->dk_hero.hp : &s->hero.hp;
     *victim_hp -= dmg;
    }
    if(p->status_apply) apply_party_status(s, dk_ctrl, p->status_apply, 4.0f);
    div_world_sim_spawn_fx(s, DIV_FX_HIT, *ax, *ay, 0xff5050u, 0.3f);
    p->active=false;
    if (check_dd1_game_over(s)) return;
   }
  } else {
   div_sim_entity_t *e=entity(s,p->target_id);
   if(e&&e->alive){
    double vx=p->x-ox,vy=p->y-oy,den=vx*vx+vy*vy,t=den>0?((e->x-ox)*vx+(e->y-oy)*vy)/den:0;
    t=fmax(0,fmin(1,t));
    if(dist(ox+vx*t,oy+vy*t,e->x,e->y)<36){
     if(p->kind==DIV_PROJ_FIREBALL){
      apply_legacy_status(&e->status_mask, s->ent_status_timers[e - s->entities], &e->status_timer, DIV_STATUS_BURN, 3.0f);
      div_world_sim_spawn_fx(s,DIV_FX_FIRE,e->x,e->y,0xff7020u,0.45f);
     }
     div_world_sim_apply_enemy_damage(s,story,e,s->retail_world_active && p->kind==DIV_PROJ_FIREBALL ? resist_damage(p->damage,s->ent_ext[e-s->entities].resists[0]) : p->damage);
     p->active=false; if(hit)*hit=true;
    }
   }
  }
  if(p->ttl<=0)p->active=false;
 }
 for (uint32_t i = 0; i < s->entity_count; ++i) {
     div_sim_entity_t *e = &s->entities[i];
     if(s->ent_ext[i].is_summon) {
         s->ent_ext[i].summon_ttl-=dt;
         if(!e->alive || s->ent_ext[i].summon_ttl<=0.0f) { drop_entity_refs(s,e->id); --s->entity_count; copy_entity_slot(s,i,s->entity_count); prior_anim[i]=prior_anim[s->entity_count]; --i; continue; }
         e->attack_cd-=dt; div_sim_entity_t *foe=NULL; double best=180.0;
         for(uint32_t j=0;j<s->entity_count;++j) { div_sim_entity_t *c=&s->entities[j]; double d=dist(e->x,e->y,c->x,c->y); if(c->kind==DIV_ENT_ENEMY&&c->alive&&d<best) { foe=c; best=d; } }
         if(foe && e->attack_cd<=0.0f) { e->attack_cd=1.0f; div_world_sim_apply_enemy_damage(s,story,foe,e->atk>0?e->atk:5); }
         continue;
     }
     if (e->anim_timer > 0) e->anim_timer = fmaxf(0.0f, e->anim_timer - dt);
     if (!e->alive && e->kind==DIV_ENT_ENEMY) e->anim_state=DIV_ANIM_DIE;
     else if (e->anim_timer <= 0) e->anim_state=DIV_ANIM_IDLE;
     if (e->kind == DIV_ENT_TRAP && e->alive && dist(*ax, *ay, e->x, e->y) < 30.0) {
         e->alive = false;
         int tdmg = e->atk > 0 ? e->atk : 10;
         s->hero.hp = s->hero.hp > tdmg ? s->hero.hp - tdmg :
                      (!s->is_bd && s->dd1_game_over_enabled ? 0 : 1);
         div_world_sim_add_popup(s, *ax, *ay - 24, 0xff4040u, "TRAP!");
         div_world_sim_spawn_fx(s, DIV_FX_HIT, e->x, e->y, 0xff4040u, 0.5f);
         if (check_dd1_game_over(s)) return;
     }
     if (e->kind != DIV_ENT_ENEMY || !e->alive) continue;
     restore_legacy_status(&e->status_mask, s->ent_status_timers[i], e->status_timer);
     tick_status_mask(&e->status_mask, s->ent_status_timers[i], dt, do_dot, &dot, s->retail_world_active ? s->ent_ext[i].resists : NULL);
     e->status_timer = max_status_timer(s->ent_status_timers[i]);
     if (dot > 0) {
         bool lethal = dot >= e->hp;
         div_world_sim_apply_enemy_damage(s, story, e, dot);
         if (lethal) continue;
     }
     if (e->status_mask & DIV_STATUS_STUN) continue;
     double e_spd = (e->status_mask & DIV_STATUS_FREEZE) ? 0.5 : 1.0;
     double d = dist(*ax, *ay, e->x, e->y);
     s->ent_ext[i].fleeing=s->retail_world_active && e->ai_role!=DIV_AI_BOSS && e->max_hp>0 && (int64_t)e->hp*5<e->max_hp;
     if(s->ent_ext[i].fleeing) {
         double den=d>0.001?d:1.0, nx=e->x+(e->x-*ax)/den*70.0*e_spd*dt, ny=e->y+(e->y-*ay)/den*70.0*e_spd*dt;
         if(walk(s,scene,nx,ny)) { e->dir8=div_world_sim_dir8_from_vec(nx-e->x,ny-e->y); e->x=nx; e->y=ny; e->anim_state=DIV_ANIM_WALK; }
         continue;
     }
     double aggro_r = (e->ai_role == DIV_AI_BOSS) ? 380.0 : (e->ai_role == DIV_AI_RANGED || e->ai_role == DIV_AI_CASTER) ? 320.0 : 260.0;
     if ((dk_ctrl?s->dk_ext.invisible_timer:s->hero_ext.invisible_timer)>0.0f) e->aggro=false;
     else if (d < aggro_r) e->aggro = true;
     if (!e->aggro) continue;
     e->attack_cd -= dt;
     bool has_los = !scene || div_world_scene_has_los(scene, (int64_t)e->x, (int64_t)e->y, (int64_t)*ax, (int64_t)*ay, s->is_bd);
     if ((e->ai_role == DIV_AI_RANGED || e->ai_role == DIV_AI_CASTER) && d >= 76.0 && d < 320.0 && has_los && e->attack_cd <= 0.0f) {
         if (!enemy_hits(s,e->atk,dk_ctrl?s->dk_ext.defense:s->hero_ext.defense)) { e->attack_cd=2.0f; e->anim_state=DIV_ANIM_ATTACK; e->anim_timer=0.35f; continue; }
         for (unsigned pi = 0; pi < DIV_SIM_MAX_PROJ; ++pi) if (!s->projs[pi].active) {
             double dd = d > 0.001 ? d : 1.0;
             s->projs[pi] = (div_sim_proj_t){
                 .active=true, .kind=(e->ai_role==DIV_AI_CASTER)?DIV_PROJ_FIREBALL:DIV_PROJ_ARROW,
                 .x=e->x, .y=e->y, .vx=(*ax-e->x)/dd*280.0, .vy=(*ay-e->y)/dd*280.0,
                 .tx=*ax, .ty=*ay, .damage=e->atk, .ttl=2.0f, .from_enemy=true,
                 .status_apply=(e->ai_role==DIV_AI_CASTER)?(uint8_t)DIV_STATUS_BURN:0u
             };
             e->attack_cd = 2.0f; e->anim_state=DIV_ANIM_ATTACK; e->anim_timer=0.35f;
             e->dir8=div_world_sim_dir8_from_vec(*ax-e->x,*ay-e->y);
             break;
         }
     } else if (d < 76 && e->attack_cd <= 0) {
         if (!enemy_hits(s,e->atk,dk_ctrl?s->dk_ext.defense:s->hero_ext.defense)) { e->attack_cd=1.0f; e->anim_state=DIV_ANIM_ATTACK; e->anim_timer=0.35f; continue; }
         int damage = e->atk - (dk_ctrl ? s->dk_hero.def : s->hero.def) / 2;
         if (damage < 1) damage = 1;
         if (s->doll_active && s->doll_def > 0) damage = damage > s->doll_def ? damage - s->doll_def : 1;
         if (e->ai_role == DIV_AI_BOSS) apply_party_status(s, dk_ctrl, DIV_STATUS_STUN, 1.0f);
         for (uint32_t ai = 0; ai < div_world_sim_total_items(s); ++ai)
             if (div_world_sim_item_at(s, ai)->qty > 0 && div_world_sim_item_at(s, ai)->equipped && div_world_sim_item_at(s, ai)->kind == DIV_ITEM_ARMOR && div_world_sim_item_at(s, ai)->durability > 0) {
                 --div_world_sim_item_at(s, ai)->durability;
                 if (div_world_sim_item_at(s, ai)->durability == 0) div_world_sim_recalc_stats(s);
                 break;
             }
         e->attack_cd = 1; e->anim_state=DIV_ANIM_ATTACK; e->anim_timer=0.35f; e->dir8=div_world_sim_dir8_from_vec(*ax-e->x,*ay-e->y);
         if (s->is_bd && s->dk_joined) {
             apply_bd_soulforge_damage(s, dk_ctrl, damage);
         } else {
             int32_t *victim_hp = dk_ctrl ? &s->dk_hero.hp : &s->hero.hp;
             *victim_hp -= damage;
             if (check_dd1_game_over(s)) return;
             if (s->hero.hp <= 0) {
                 s->hero.hp = s->hero.max_hp * 3 / 5;
                 s->x = s->spawn_x;
                 s->y = s->spawn_y;
                 s->dkx = s->spawn_x - 32;
                 s->dky = s->spawn_y;
                 s->path_len = s->path_idx = 0;
             }
         }
     } else if (d >= 76) {
         double n = fmin(70 * e_spd * dt, d - 75);
         double nx = e->x + (*ax - e->x) / d * n, ny = e->y + (*ay - e->y) / d * n;
         if (walk(s, scene, nx, ny)) {
             e->dir8=div_world_sim_dir8_from_vec(nx-e->x,ny-e->y); if(e->anim_timer<=0) e->anim_state=DIV_ANIM_WALK;
             e->x = nx;
             e->y = ny;
         } else if (enemy_step_around(s, scene, e, *ax, *ay, n)) {
             if (e->anim_timer<=0) e->anim_state=DIV_ANIM_WALK;
         }
     }
 }
 for(uint32_t i=0;i<s->entity_count && i<DIV_SIM_MAX_ENTITIES;++i) { if(s->entities[i].anim_state!=prior_anim[i]) s->ent_ext[i].ent_anim_time=0.0f; else s->ent_ext[i].ent_anim_time+=dt; }
 if (s->x!=old_x || s->y!=old_y) { if(s->hero_anim_state!=DIV_ANIM_ATTACK) { s->hero_dir8=div_world_sim_dir8_from_vec(s->x-old_x,s->y-old_y); s->hero_anim_state=DIV_ANIM_WALK; } }
 if (s->dkx!=old_dkx || s->dky!=old_dky) { if(s->dk_anim_state!=DIV_ANIM_ATTACK) { s->dk_dir8=div_world_sim_dir8_from_vec(s->dkx-old_dkx,s->dky-old_dky); s->dk_anim_state=DIV_ANIM_WALK; } }
 float goal = scene && !s->is_bd &&
              !div_world_scene_is_indoor_tile(scene, (int64_t)*ax, (int64_t)*ay) ? 1.0f : 0.0f;
 float rate = 3 * dt;
 if (s->roof_alpha < goal) s->roof_alpha = fminf(goal, s->roof_alpha + rate);
 else s->roof_alpha = fmaxf(goal, s->roof_alpha - rate);
}
typedef struct {
    uint32_t id, kind; char name[40]; double x, y, home_x, home_y;
    uint32_t sprite_id; int32_t hp, max_hp, atk, xp_value, gold_value;
    bool alive, looted, open, aggro; float attack_cd; uint32_t npc_index;
} div_sim_entity_v1_t;
typedef struct { uint32_t id, kind; char name[32]; int32_t qty, value; bool equipped; } div_sim_item_v1_t;
typedef struct { int32_t hp, max_hp, mp, max_mp, stamina, level, xp, xp_next; int32_t str, agi, intel, con, stat_points, gold, atk, def; } div_sim_hero_v1_t;
typedef struct { bool active; uint32_t kind; double x, y, vx, vy, tx, ty; int32_t damage; float ttl; uint32_t target_id; } div_sim_proj_v1_t;
typedef struct {
    bool is_bd, dk_joined, paused; uint32_t party_active;
    double x, y, dkx, dky, spawn_x, spawn_y; float hero_yaw, dk_yaw;
    double pyramid_x, pyramid_y; bool pyramid_placed;
    float roof_alpha, attack_cd, anim_time, footstep_timer;
    uint32_t kills, saves_done, rng_state, target_entity_id;
    double path_x[DIV_SIM_MAX_PATH], path_y[DIV_SIM_MAX_PATH]; uint32_t path_len, path_idx;
    bool pending_dialog; uint32_t pending_dialog_npc;
    div_sim_cmd_t cmd_queue[DIV_SIM_MAX_CMD_QUEUE]; uint32_t cmd_queue_len;
    uint32_t queued_cmd, queued_entity_id; double queued_x, queued_y;
    div_sim_hero_v1_t hero; div_sim_item_v1_t items[DIV_SIM_MAX_ITEMS]; uint32_t item_count;
    div_sim_entity_v1_t entities[32]; uint32_t entity_count;
    div_sim_proj_v1_t projs[DIV_SIM_MAX_PROJ]; div_sim_popup_t popups[DIV_SIM_MAX_POPUPS];
} div_world_sim_v1_t;
typedef struct {
    div_world_sim_v1_t sim;
    uint32_t osiris_rules_executed, osiris_goals_completed, quest_count;
    uint32_t quest_ids[DIV_STORY_MAX_QUESTS]; uint8_t quest_states[DIV_STORY_MAX_QUESTS];
} save_payload_v1_t;

typedef struct { uint32_t id, kind; char name[32]; int32_t qty, value; bool equipped; } div_sim_item_v2_t;
typedef struct { int32_t hp, max_hp, mp, max_mp, stamina, level, xp, xp_next; int32_t str, agi, intel, con, stat_points, gold, atk, def; } div_sim_hero_v2_t;
typedef struct { uint32_t id, kind; uint64_t world_instance_id; char name[40]; double x, y, home_x, home_y; uint32_t sprite_id; int32_t hp, max_hp, atk, xp_value, gold_value; bool alive, looted, open, aggro; float attack_cd; uint32_t npc_index; uint8_t dir8, anim_state, ai_role, status_mask; float anim_timer, status_timer; char creature_dir[32]; uint32_t portal_target_map; int32_t portal_tx, portal_ty; bool is_merchant; uint8_t lock_level; } div_sim_entity_v2_t;
typedef struct { bool active; uint32_t kind; double x, y, vx, vy, tx, ty; int32_t damage; float ttl; uint32_t target_id; } div_sim_proj_v2_t;
typedef struct {
    uint32_t current_map_or_act; uint8_t character_class, character_gender; uint32_t portrait_id; uint8_t hero_dir8, hero_anim_state, dk_dir8, dk_anim_state; bool map_transition_pending; uint32_t pending_target_map; int32_t pending_target_tx, pending_target_ty;
    uint32_t map_defeated_mask[6], map_looted_mask[6], map_door_mask[6];
    uint64_t *cleared_instances[6]; uint32_t cleared_instance_count[6], cleared_instance_cap[6];
    uint32_t saved_loot_count[6]; float saved_loot_x[6][DIV_SIM_MAX_SAVED_LOOT], saved_loot_y[6][DIV_SIM_MAX_SAVED_LOOT];
    uint32_t saved_enemy_count[6]; uint64_t saved_enemy_key[6][DIV_SIM_MAX_SAVED_ENEMIES]; int32_t saved_enemy_hp[6][DIV_SIM_MAX_SAVED_ENEMIES];
    float saved_enemy_x[6][DIV_SIM_MAX_SAVED_ENEMIES], saved_enemy_y[6][DIV_SIM_MAX_SAVED_ENEMIES];
    bool map_pyramid_placed[6]; double map_pyramid_x[6], map_pyramid_y[6];
    bool is_bd, dk_joined, bd_started_joined, paused; uint32_t party_active;
    double x, y, dkx, dky, spawn_x, spawn_y; float hero_yaw, dk_yaw;
    double pyramid_x, pyramid_y; bool pyramid_placed;
    float roof_alpha, attack_cd, anim_time, footstep_timer;
    uint32_t kills, saves_done, rng_state, target_entity_id;
    double path_x[DIV_SIM_MAX_PATH], path_y[DIV_SIM_MAX_PATH]; uint32_t path_len, path_idx;
    bool pending_dialog; uint32_t pending_dialog_npc;
    div_sim_cmd_t cmd_queue[DIV_SIM_MAX_CMD_QUEUE]; uint32_t cmd_queue_len;
    uint32_t queued_cmd, queued_entity_id; double queued_x, queued_y;
    div_sim_hero_v2_t hero; div_sim_item_v2_t items[DIV_SIM_MAX_ITEMS]; uint32_t item_count;
    div_sim_entity_v2_t entities[DIV_SIM_MAX_ENTITIES]; uint32_t entity_count, next_entity_id;
    div_sim_proj_v2_t projs[DIV_SIM_MAX_PROJ]; div_sim_popup_t popups[DIV_SIM_MAX_POPUPS];
} div_world_sim_v2_t;
typedef struct {
    div_world_sim_v2_t sim;
    uint32_t osiris_rules_executed, osiris_goals_completed;
    uint32_t quest_count;
    uint32_t quest_ids[DIV_STORY_MAX_QUESTS];
    uint8_t quest_states[DIV_STORY_MAX_QUESTS];
} save_payload_v2_t;

typedef struct {
    uint32_t current_map_or_act; uint8_t character_class, character_gender; uint32_t portrait_id; uint8_t hero_dir8, hero_anim_state, dk_dir8, dk_anim_state; bool map_transition_pending; uint32_t pending_target_map; int32_t pending_target_tx, pending_target_ty;
    uint32_t map_defeated_mask[6], map_looted_mask[6], map_door_mask[6];
    uint64_t *cleared_instances[6]; uint32_t cleared_instance_count[6], cleared_instance_cap[6];
    uint32_t saved_loot_count[6]; float saved_loot_x[6][DIV_SIM_MAX_SAVED_LOOT], saved_loot_y[6][DIV_SIM_MAX_SAVED_LOOT];
    uint32_t saved_enemy_count[6]; uint64_t saved_enemy_key[6][DIV_SIM_MAX_SAVED_ENEMIES]; int32_t saved_enemy_hp[6][DIV_SIM_MAX_SAVED_ENEMIES];
    float saved_enemy_x[6][DIV_SIM_MAX_SAVED_ENEMIES], saved_enemy_y[6][DIV_SIM_MAX_SAVED_ENEMIES];
    bool map_pyramid_placed[6]; double map_pyramid_x[6], map_pyramid_y[6];
    bool is_bd, dk_joined, bd_started_joined, paused; uint32_t party_active;
    double x, y, dkx, dky, spawn_x, spawn_y; float hero_yaw, dk_yaw;
    double pyramid_x, pyramid_y; bool pyramid_placed;
    float roof_alpha, attack_cd, anim_time, footstep_timer;
    uint32_t kills, saves_done, rng_state, target_entity_id;
    double path_x[DIV_SIM_MAX_PATH], path_y[DIV_SIM_MAX_PATH]; uint32_t path_len, path_idx;
    bool pending_dialog; uint32_t pending_dialog_npc;
    div_sim_cmd_t cmd_queue[DIV_SIM_MAX_CMD_QUEUE]; uint32_t cmd_queue_len;
    uint32_t queued_cmd, queued_entity_id; double queued_x, queued_y;
    div_sim_hero_t hero; div_sim_item_t items[DIV_SIM_MAX_ITEMS]; uint32_t item_count;
    div_sim_entity_t entities[DIV_SIM_MAX_ENTITIES]; uint32_t entity_count, next_entity_id;
    div_sim_proj_t projs[DIV_SIM_MAX_PROJ]; div_sim_popup_t popups[DIV_SIM_MAX_POPUPS];
    uint8_t hero_status_mask; float hero_status_timer; float status_tick_accum;
    bool doll_active; double doll_x, doll_y; int32_t doll_hp, doll_max_hp; float doll_attack_cd;
    div_sim_fx_t fx[DIV_SIM_MAX_FX]; uint32_t fx_head;
    div_sim_item_t merchant_items[DIV_SIM_MAX_MERCHANT_ITEMS]; uint32_t merchant_item_count;
} div_world_sim_v3_t;
typedef struct {
    div_world_sim_v3_t sim;
    uint32_t osiris_rules_executed, osiris_goals_completed;
    uint32_t quest_count;
    uint32_t quest_ids[DIV_STORY_MAX_QUESTS];
    uint8_t quest_states[DIV_STORY_MAX_QUESTS];
} save_payload_v3_t;
static_assert(offsetof(div_world_sim_t, skill_levels) == sizeof(div_world_sim_v3_t), "v3 prefix layout must match");

typedef struct {
    div_world_sim_v3_t v3;
    uint8_t skill_levels[DIV_SIM_MAX_SKILLS];
    float skill_cds[DIV_SIM_MAX_SKILLS];
    uint32_t skill_hotbar[6];
    int32_t skill_points;
    div_sim_hero_t dk_hero;
    uint8_t doll_class;
    bool in_battlefield;
    uint32_t bf_floor, bf_return_map;
    double bf_return_x, bf_return_y;
    bool game_over;
    uint32_t active_book_idx;
    float haste_timer, warcry_timer;
} div_world_sim_v4_t;
typedef struct {
    div_world_sim_v4_t sim;
    uint32_t osiris_rules_executed, osiris_goals_completed;
    uint32_t quest_count;
    uint32_t quest_ids[DIV_STORY_MAX_QUESTS];
    uint8_t quest_states[DIV_STORY_MAX_QUESTS];
} save_payload_v4_t;
static_assert(offsetof(div_world_sim_t, day_phase) == sizeof(div_world_sim_v4_t), "v4 prefix layout must match");

typedef struct {
    div_world_sim_v4_t v4;
    float day_phase;
    uint32_t shroud_explored_count;
} div_world_sim_v5_t;
typedef struct {
    div_world_sim_v5_t sim;
    uint32_t osiris_rules_executed, osiris_goals_completed;
    uint32_t quest_count;
    uint32_t quest_ids[DIV_STORY_MAX_QUESTS];
    uint8_t quest_states[DIV_STORY_MAX_QUESTS];
} save_payload_v5_t;
static_assert(offsetof(div_world_sim_t, extra_item_count) == sizeof(div_world_sim_v5_t), "v5 prefix layout must match");

typedef struct {
    div_world_sim_v5_t v5;
    uint32_t extra_item_count;
    div_sim_item_t extra_items[DIV_SIM_EXTRA_ITEMS];
} div_world_sim_v6_t;
static_assert(offsetof(div_world_sim_t, dk_item_count) == sizeof(div_world_sim_v6_t), "v6 prefix layout must match");

typedef struct {
    div_world_sim_v6_t sim;
    uint32_t osiris_rules_executed, osiris_goals_completed;
    uint32_t quest_count;
    uint32_t quest_ids[DIV_STORY_MAX_QUESTS];
    uint8_t quest_states[DIV_STORY_MAX_QUESTS];
} save_payload_t;

size_t div_world_sim_payload_size(uint32_t version)
{
    switch (version) {
    case 1u: return sizeof(save_payload_v1_t);
    case 2u: return sizeof(save_payload_v2_t);
    case 3u: return sizeof(save_payload_v3_t);
    case 4u: return sizeof(save_payload_v4_t);
    case 5u: return sizeof(save_payload_v5_t);
    case 6u: case 7u: case 8u: case 9u: case 10u: case 11u: case 12u: case 13u: return sizeof(save_payload_t);
    default: return 0u;
    }
}
#define ADA_MAX (1024u*1024u)
#define DIV_SIM_OSI_MAGIC_V1 "DVOS1\0\0\0"
#define DIV_SIM_OSI_MAGIC_V2 "DVOS2\0\0\0"
#define DIV_SIM_OSI_MAGIC_V3 "DVOS3\0\0\0"
#define DIV_SIM_ALIAS_MAGIC "DVAL1\0\0\0"
#define DIV_SIM_ALIAS_REC_BYTES (4u + 4u + 8u + 4u + 512u)
#define DIV_SIM_PENDING_DLG_MAGIC "DVPD1\0\0\0"
#define DIV_SIM_PENDING_DLG_REC_BYTES (4u + 4u + 8u + 4u + 512u + 64u)
#define DIV_SIM_MAX_V9_EXTRA_BYTES \
    ((uint64_t)ADA_MAX + 28u + (uint64_t)1048576u * 8u + \
     1u + 8u + (uint64_t)DIV_SIM_THUMB_BYTES + \
     8u + (uint64_t)DIV_SIM_DD1_FLAGS_BYTES + 4u + (uint64_t)DIV_OSI_RT_MAX_SERIAL_BYTES + \
     8u + 4u + (uint64_t)DIV_STORY_MAX_ALIASES * DIV_SIM_ALIAS_REC_BYTES + \
     8u + 4u + (uint64_t)DIV_STORY_MAX_PENDING_DIALOGS * DIV_SIM_PENDING_DLG_REC_BYTES)
#define DIV_SIM_SHROUD_MAGIC "DVSH1\0\0\0"
#define DIV_SIM_AUTOMAP_BITS_BYTES (DIV_SIM_AUTOMAP_SHROUD_BYTES / 8u)
#define DIV_SIM_MAX_V11_EXTRA_BYTES \
    (DIV_SIM_MAX_V9_EXTRA_BYTES + 8u + 1u + (uint64_t)DIV_SIM_AUTOMAP_BITS_BYTES + 4u + (uint64_t)DIV_SIM_SCENE_SHROUD_BYTES)
#define DIV_SIM_PENDING_EFF_MAGIC "DVPE1\0\0\0"
#define DIV_SIM_PENDING_EFF_REC_BYTES (1u + 4u + 8u + 4u)
#define DIV_SIM_MAX_V12_EXTRA_BYTES (DIV_SIM_MAX_V11_EXTRA_BYTES + 8u + 4u + (uint64_t)DIV_STORY_MAX_PENDING_EFFECTS * DIV_SIM_PENDING_EFF_REC_BYTES)
#define DIV_SIM_DK_FIXED_BYTES (8u + 4u + 4u + 4u + 4u + DIV_SIM_MAX_SKILLS + DIV_SIM_MAX_SKILLS * 4u)
#define DIV_SIM_DK_ITEM_BYTES 68u
#define DIV_SIM_MAX_V13_EXTRA_BYTES (DIV_SIM_MAX_V12_EXTRA_BYTES + 4u + DIV_SIM_DK_FIXED_BYTES + DIV_SIM_MAX_ITEMS * DIV_SIM_DK_ITEM_BYTES)
#define DIV_SIM_DD1_FLAGS_BYTES (32u * 8u)
static bool valid_f32(float v) { return isfinite(v) && fabsf(v) <= 1e7f; }

static bool valid_dk_state(const div_world_sim_t *s)
{
    const div_sim_hero_t *h = &s->dk_hero;
    if (s->dk_item_count > DIV_SIM_MAX_ITEMS || s->dk_skill_points < 0 || s->dk_skill_points > 10000 ||
        !valid_f32(s->dk_warcry_timer) || s->dk_warcry_timer < 0.0f ||
        !valid_f32(s->dk_haste_timer) || s->dk_haste_timer < 0.0f ||
        h->hp < 0 || h->max_hp <= 0 || h->max_hp > 1000000 || h->hp > h->max_hp ||
        h->mp < 0 || h->max_mp <= 0 || h->max_mp > 1000000 || h->mp > h->max_mp ||
        h->str < 0 || h->str > 100000 || h->agi < 0 || h->agi > 100000 ||
        h->intel < 0 || h->intel > 100000 || h->con < 0 || h->con > 100000 ||
        h->stat_points < 0 || h->stat_points > 100000 ||
        h->level < 1 || h->xp < 0 || h->xp > 100000000 || h->xp_next <= 0 || h->xp_next > 100000000 ||
        h->atk < 0 || h->atk > 100000 || h->def < 0 || h->def > 100000 ||
        h->base_atk < 0 || h->base_atk > 100000 || h->base_def < 0 || h->base_def > 100000) return false;
    for (uint32_t i = 0u; i < DIV_SIM_MAX_SKILLS; ++i)
        if (s->dk_skill_levels[i] > 5u ||
            !valid_f32(s->dk_skill_cds[i]) || s->dk_skill_cds[i] < 0.0f) return false;
    uint32_t equipped_mask = 0u;
    for (uint32_t i = 0u; i < s->dk_item_count; ++i) {
        const div_sim_item_t *it = &s->dk_items[i];
        if (!valid_v6_item(it)) return false;
        if (it->equipped) {
            if (equipped_mask & (1u << it->slot)) return false;
            equipped_mask |= 1u << it->slot;
        }
    }
    return true;
}

static_assert(sizeof(float) == sizeof(uint32_t) && FLT_RADIX == 2 &&
              FLT_MANT_DIG == 24 && FLT_MIN_EXP == -125 && FLT_MAX_EXP == 128,
              "DVDK1 requires IEEE-754 binary32 floats");
static uint32_t f32_to_bits(float v)
{
    uint32_t bits;
    memcpy(&bits, &v, sizeof bits);
    return bits;
}

static float bits_to_f32(uint32_t b)
{
    float v;
    memcpy(&v, &b, sizeof v);
    return v;
}

static void put32(uint8_t *p,uint32_t n){p[0]=(uint8_t)n;p[1]=(uint8_t)(n>>8);p[2]=(uint8_t)(n>>16);p[3]=(uint8_t)(n>>24);}
static uint32_t get32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static void put64(uint8_t *p,uint64_t n){put32(p,(uint32_t)n);put32(p+4,(uint32_t)(n>>32));}
static uint64_t get64(const uint8_t *p){return (uint64_t)get32(p)|((uint64_t)get32(p+4)<<32);}

static bool ascii_ci_eq(const char *p, const char *q)
{
    while (*p && *q) {
        unsigned char ca = (unsigned char)*p, cb = (unsigned char)*q;
        if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca + ('a' - 'A'));
        if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb + ('a' - 'A'));
        if (ca != cb) return false;
        ++p; ++q;
    }
    return *p == *q;
}

static int32_t wire_i32(uint32_t v)
{
    return v <= INT32_MAX ? (int32_t)v : (int32_t)((int64_t)v - INT64_C(4294967296));
}

static void write_dk_chunk(uint8_t *dst, const div_world_sim_t *s)
{
    memcpy(dst, DIV_SIM_DK_MAGIC, 8u);
    put32(dst + 8u, s->dk_item_count);
    put32(dst + 12u, (uint32_t)s->dk_skill_points);
    put32(dst + 16u, f32_to_bits(s->dk_warcry_timer));
    put32(dst + 20u, f32_to_bits(s->dk_haste_timer));
    memcpy(dst + 24u, s->dk_skill_levels, DIV_SIM_MAX_SKILLS);
    for (uint32_t i = 0u; i < DIV_SIM_MAX_SKILLS; ++i)
        put32(dst + 24u + DIV_SIM_MAX_SKILLS + i * 4u, f32_to_bits(s->dk_skill_cds[i]));
    dst += DIV_SIM_DK_FIXED_BYTES;
    for (uint32_t i = 0u; i < s->dk_item_count; ++i, dst += DIV_SIM_DK_ITEM_BYTES) {
        const div_sim_item_t *it = &s->dk_items[i];
        put32(dst, it->id);
        put32(dst + 4u, it->kind);
        memset(dst + 8u, 0, 32u);
        memcpy(dst + 8u, it->name, strlen(it->name));
        put32(dst + 40u, (uint32_t)it->qty);
        put32(dst + 44u, (uint32_t)it->value);
        dst[48] = it->equipped ? 1u : 0u;
        dst[49] = it->slot;
        dst[50] = it->charm_bonus;
        dst[51] = 0u;
        put32(dst + 52u, (uint32_t)it->power);
        put32(dst + 56u, (uint32_t)it->durability);
        put32(dst + 60u, (uint32_t)it->max_durability);
        put32(dst + 64u, (uint32_t)it->weight);
    }
}

static bool read_dk_chunk(div_world_sim_t *s, const uint8_t *src, size_t len)
{
    if (len < DIV_SIM_DK_FIXED_BYTES || memcmp(src, DIV_SIM_DK_MAGIC, 8u) != 0) return false;
    s->dk_item_count = get32(src + 8u);
    if (s->dk_item_count > DIV_SIM_MAX_ITEMS ||
        len - DIV_SIM_DK_FIXED_BYTES != (size_t)s->dk_item_count * DIV_SIM_DK_ITEM_BYTES) return false;
    s->dk_skill_points = wire_i32(get32(src + 12u));
    s->dk_warcry_timer = bits_to_f32(get32(src + 16u));
    s->dk_haste_timer = bits_to_f32(get32(src + 20u));
    memcpy(s->dk_skill_levels, src + 24u, DIV_SIM_MAX_SKILLS);
    for (uint32_t i = 0u; i < DIV_SIM_MAX_SKILLS; ++i)
        s->dk_skill_cds[i] = bits_to_f32(get32(src + 24u + DIV_SIM_MAX_SKILLS + i * 4u));
    src += DIV_SIM_DK_FIXED_BYTES;
    for (uint32_t i = 0u; i < s->dk_item_count; ++i, src += DIV_SIM_DK_ITEM_BYTES) {
        if (src[48] > 1u || src[51] != 0u) return false;
        div_sim_item_t *it = &s->dk_items[i];
        it->id = get32(src);
        it->kind = get32(src + 4u);
        memcpy(it->name, src + 8u, 32u);
        it->qty = wire_i32(get32(src + 40u));
        it->value = wire_i32(get32(src + 44u));
        it->equipped = src[48] != 0u;
        it->slot = src[49];
        it->charm_bonus = src[50];
        it->power = wire_i32(get32(src + 52u));
        it->durability = wire_i32(get32(src + 56u));
        it->max_durability = wire_i32(get32(src + 60u));
        it->weight = wire_i32(get32(src + 64u));
    }
    return valid_dk_state(s);
}

static div_status_t validate_pending_effects(const div_story_pending_effect_t *items, uint32_t count, bool is_bd)
{
    uint32_t *slots = calloc(8192u, sizeof *slots);
    if (!slots) return DIV_ERR_INTERNAL;
    div_status_t result = DIV_OK;
    for (uint32_t i = 0u; i < count; ++i) {
        const div_story_pending_effect_t *e = &items[i];
        if (e->map_id > DIV_STORY_EFFECT_ANY_MAP ||
            (e->map_id == DIV_STORY_EFFECT_ANY_MAP && is_bd) ||
            e->kind < DIV_STORY_EFFECT_SET_HP || e->kind > DIV_STORY_EFFECT_RESURRECT ||
            (e->kind == DIV_STORY_EFFECT_SET_HP ? e->value <= 0 : e->value != 0) ||
            e->world_instance_id == 0u) { result = DIV_ERR_INVALID; break; }
        uint32_t h = 2166136261u ^ e->kind;
        h = (h ^ e->map_id) * 16777619u;
        h = (h ^ (uint32_t)e->world_instance_id) * 16777619u;
        h = (h ^ (uint32_t)(e->world_instance_id >> 32)) * 16777619u;
        uint32_t pos = h & 8191u;
        while (slots[pos]) {
            const div_story_pending_effect_t *other = &items[slots[pos] - 1u];
            if (other->map_id == e->map_id && other->kind == e->kind && other->world_instance_id == e->world_instance_id) { result = DIV_ERR_INVALID; break; }
            pos = (pos + 1u) & 8191u;
        }
        if (result != DIV_OK) break;
        slots[pos] = i + 1u;
    }
    free(slots);
    return result;
}



static bool pending_dialog_dup(const div_story_pending_dialog_t *a, const div_story_pending_dialog_t *b)
{
    bool a_unres = (a->world_instance_id == 0u && a->npc_index == DIV_STORY_PENDING_UNRESOLVED_NPC);
    bool b_unres = (b->world_instance_id == 0u && b->npc_index == DIV_STORY_PENDING_UNRESOLVED_NPC);
    if (a_unres != b_unres) return false;
    if (a_unres) return ascii_ci_eq(a->npc_name, b->npc_name) && ascii_ci_eq(a->dialog_name, b->dialog_name);
    return a->map_id == b->map_id &&
        (a->world_instance_id == 0u ? a->entity_id : 0u) ==
            (b->world_instance_id == 0u ? b->entity_id : 0u) &&
        a->world_instance_id == b->world_instance_id &&
        a->npc_index == b->npc_index && ascii_ci_eq(a->dialog_name, b->dialog_name);
}

static uint64_t hash_pending_dialog(const div_story_pending_dialog_t *d)
{
    uint64_t h = UINT64_C(14695981039346656037);
    bool unres = (d->world_instance_id == 0u && d->npc_index == DIV_STORY_PENDING_UNRESOLVED_NPC);
    if (unres) {
        h = (h ^ 0u) * UINT64_C(1099511628211);
        for (const char *p = d->npc_name; *p; ++p) {
            unsigned char c = (unsigned char)*p;
            if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + ('a' - 'A'));
            h = (h ^ (uint64_t)c) * UINT64_C(1099511628211);
        }
        h = (h ^ 0u) * UINT64_C(1099511628211);
    } else {
        h = (h ^ 1u) * UINT64_C(1099511628211);
        for (unsigned b = 0u; b < 4u; ++b)
            h = (h ^ (((uint64_t)d->map_id >> (b * 8u)) & 0xFFu)) * UINT64_C(1099511628211);
        uint32_t key_eid = (d->world_instance_id == 0u) ? d->entity_id : 0u;
        for (unsigned b = 0u; b < 4u; ++b)
            h = (h ^ (((uint64_t)key_eid >> (b * 8u)) & 0xFFu)) * UINT64_C(1099511628211);
        for (unsigned b = 0u; b < 8u; ++b)
            h = (h ^ ((d->world_instance_id >> (b * 8u)) & 0xFFu)) * UINT64_C(1099511628211);
        for (unsigned b = 0u; b < 4u; ++b)
            h = (h ^ (((uint64_t)d->npc_index >> (b * 8u)) & 0xFFu)) * UINT64_C(1099511628211);
    }
    for (const char *p = d->dialog_name; *p; ++p) {
        unsigned char c = (unsigned char)*p;
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + ('a' - 'A'));
        h = (h ^ (uint64_t)c) * UINT64_C(1099511628211);
    }
    h ^= h >> 30;
    h *= UINT64_C(0xbf58476d1ce4e5b9);
    h ^= h >> 27;
    h *= UINT64_C(0x94d049bb133111eb);
    h ^= h >> 31;
    return h;
}

static div_status_t validate_pending_dialogs(const div_story_pending_dialog_t *items, uint32_t count)
{
    if (count == 0u) return DIV_OK;
    if (!items) return DIV_ERR_INVALID;
    for (uint32_t i = 0u; i < count; ++i) {
        const div_story_pending_dialog_t *d = &items[i];
        if (!d->npc_name[0] || !memchr(d->npc_name, '\0', 512u) ||
            !memchr(d->dialog_name, '\0', 64u)) return DIV_ERR_INVALID;
        if (d->world_instance_id == 0u && d->npc_index == DIV_STORY_PENDING_UNRESOLVED_NPC &&
            (d->map_id != 0u || d->entity_id != 0u)) return DIV_ERR_INVALID;
    }
    if (count == 1u) return DIV_OK;
    size_t cap = 4u;
    while (cap / 2u < (size_t)count) {
        if (cap > SIZE_MAX / 2u) return DIV_ERR_BOUNDS;
        cap *= 2u;
    }
    if (cap > SIZE_MAX / sizeof(uint32_t)) return DIV_ERR_BOUNDS;
    uint32_t *slots = malloc(cap * sizeof(*slots));
    if (!slots) return DIV_ERR_INTERNAL;
    memset(slots, 0xFF, cap * sizeof(*slots));
    size_t mask = cap - 1u;
    for (uint32_t i = 0u; i < count; ++i) {
        const div_story_pending_dialog_t *d = &items[i];
        size_t s = (size_t)hash_pending_dialog(d) & mask;
        while (slots[s] != UINT32_MAX) {
            if (pending_dialog_dup(&items[slots[s]], d)) {
                free(slots);
                return DIV_ERR_INVALID;
            }
            s = (s + 1u) & mask;
        }
        slots[s] = i;
    }
    free(slots);
    return DIV_OK;
}

static div_status_t canonicalize_dedup_pending_dialogs(const div_story_runtime_t *story,
                                                        div_story_pending_dialog_t *items,
                                                        uint32_t *io_count)
{
    if (!story || !items || !io_count || *io_count == 0u) return DIV_OK;
    for (uint32_t i = 0u; i < *io_count; ++i) {
        const char *canon = div_story_runtime_canonical_dialog_name(story, story->is_bd, items[i].dialog_name);
        if (canon && canon != items[i].dialog_name) {
            size_t len = strlen(canon);
            if (len < sizeof(items[i].dialog_name)) memcpy(items[i].dialog_name, canon, len + 1u);
        }
    }
    if (*io_count == 1u) return DIV_OK;
    size_t cap = 4u;
    while (cap / 2u < (size_t)*io_count) {
        if (cap > SIZE_MAX / 2u) return DIV_ERR_BOUNDS;
        cap *= 2u;
    }
    if (cap > SIZE_MAX / sizeof(uint32_t)) return DIV_ERR_BOUNDS;
    uint32_t *slots = malloc(cap * sizeof(*slots));
    if (!slots) return DIV_ERR_INTERNAL;
    memset(slots, 0xFF, cap * sizeof(*slots));
    size_t mask = cap - 1u;
    uint32_t write_idx = 0u;
    for (uint32_t i = 0u; i < *io_count; ++i) {
        size_t s = (size_t)hash_pending_dialog(&items[i]) & mask;
        while (slots[s] != UINT32_MAX && !pending_dialog_dup(&items[slots[s]], &items[i]))
            s = (s + 1u) & mask;
        if (slots[s] != UINT32_MAX) continue;
        if (write_idx != i) items[write_idx] = items[i];
        slots[s] = write_idx++;
    }
    free(slots);
    *io_count = write_idx;
    return DIV_OK;
}

div_status_t div_world_sim_save_file_ex(const div_world_sim_t *s, const div_story_runtime_t *story,
    const char *path, const uint8_t *thumb_rgb, size_t thumb_len,
    const uint8_t *automap_shroud, size_t automap_len, const uint8_t *scene_shroud, size_t scene_shroud_len)
{
    if ((automap_shroud && automap_len != DIV_SIM_AUTOMAP_SHROUD_BYTES) || (!automap_shroud && automap_len != 0u) ||
        (scene_shroud && (scene_shroud_len != DIV_SIM_SCENE_SHROUD_BYTES || scene_shroud[0] != 1u)) ||
        (!scene_shroud && scene_shroud_len != 0u)) return DIV_ERR_INVALID;
    if (automap_shroud) {
        for (size_t i = 0u; i < automap_len; ++i) if (automap_shroud[i] > 1u) return DIV_ERR_INVALID;
    }
    bool has_shroud_block = automap_shroud != NULL || scene_shroud != NULL;
    bool has_eff_block = story && story->pending_effect_count > 0u;
    bool write_shroud_block = has_shroud_block || has_eff_block;
    if (has_shroud_block && !story) return DIV_ERR_INVALID;
    if ((thumb_rgb && thumb_len != DIV_SIM_THUMB_BYTES) || (!thumb_rgb && thumb_len != 0u)) return DIV_ERR_INVALID;
    if (!s || !path || (story && story->quest_count > DIV_STORY_MAX_QUESTS)) return DIV_ERR_INVALID;
    bool has_cmd_potion = (s->queued_cmd == DIV_CMD_USE_POTION);
    for (uint32_t i = 0u; !has_cmd_potion && i < s->cmd_queue_len && i < DIV_SIM_MAX_CMD_QUEUE; ++i) {
        if (s->cmd_queue[i].cmd == DIV_CMD_USE_POTION) has_cmd_potion = true;
    }
    bool write_v13 = s->is_bd || has_cmd_potion;
    if (story) {
        if (story->pending_effect_count > DIV_STORY_MAX_PENDING_EFFECTS ||
            (story->pending_effect_count && !story->pending_effects)) return DIV_ERR_INVALID;
        div_status_t eff_st = validate_pending_effects(story->pending_effects, story->pending_effect_count, s->is_bd);
        if (eff_st != DIV_OK) return eff_st;
        if (story->alias_count > DIV_STORY_MAX_ALIASES || (story->alias_count && !story->aliases)) return DIV_ERR_INVALID;
        for (uint32_t i = 0u; i < story->alias_count; ++i) {
            const div_story_alias_t *a = &story->aliases[i];
            uint32_t a_eid = (a->world_instance_id == 0u) ? a->entity_id : 0u;
            if (!a->osiris_name[0] || !memchr(a->osiris_name, '\0', 512u)) return DIV_ERR_INVALID;
            for (uint32_t j = 0u; j < i; ++j) {
                const div_story_alias_t *b = &story->aliases[j];
                uint32_t b_eid = (b->world_instance_id == 0u) ? b->entity_id : 0u;
                if (b->map_id == a->map_id &&
                    b_eid == a_eid &&
                    b->world_instance_id == a->world_instance_id &&
                    b->npc_index == a->npc_index)
                    return DIV_ERR_INVALID;
            }
        }
        if (story->pending_dialog_count > DIV_STORY_MAX_PENDING_DIALOGS ||
            (story->pending_dialog_count && !story->pending_dialogs)) return DIV_ERR_INVALID;
        div_status_t pd_st = validate_pending_dialogs(story->pending_dialogs, story->pending_dialog_count);
        if (pd_st != DIV_OK) return pd_st;
    }
    if (!valid_v6_inventory(s) || (write_v13 && !valid_dk_state(s))) return DIV_ERR_INVALID;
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
    memcpy(&p.sim, s, sizeof(div_world_sim_v6_t));
    div_world_sim_v3_t *prefix = &p.sim.v5.v4.v3;
    memset(prefix->cleared_instances, 0, sizeof prefix->cleared_instances);
    memset(prefix->cleared_instance_cap, 0, sizeof prefix->cleared_instance_cap);
    prefix->saves_done = s->saves_done + 1u;
    if (story) {
        p.osiris_rules_executed = story->osiris_rules_executed;
        p.osiris_goals_completed = story->osiris_goals_completed;
        p.quest_count = story->quest_count;
        for (uint32_t i = 0; i < p.quest_count; ++i) {
            p.quest_ids[i] = story->quests[i].id;
            p.quest_states[i] = story->quests[i].state;
        }
    }

    uint64_t cleared_total = 0;
    for (uint32_t m=0; m<6u; ++m) {
        if (UINT64_MAX-cleared_total < s->cleared_instance_count[m]) return DIV_ERR_BOUNDS;
        cleared_total += s->cleared_instance_count[m];
        if (cleared_total > 1048576u) return DIV_ERR_BOUNDS;
        if (s->cleared_instance_count[m] && !s->cleared_instances[m]) return DIV_ERR_INVALID;
    }
    uint8_t *ada = malloc(ADA_MAX);
    if (!ada) return DIV_ERR_INTERNAL;
    size_t len = 0;
    if (story && div_ada_serialize_snapshot(ada, ADA_MAX, &len) != DIV_OK) { free(ada); return DIV_ERR_INTERNAL; }
    if (len > ADA_MAX) { free(ada); return DIV_ERR_INVALID; }
    size_t osi_len = 0u;
    if (story && (div_osiris_rt_serialize(&story->osiris_rt, NULL, 0u, &osi_len) != DIV_OK ||
                  osi_len > DIV_OSI_RT_MAX_SERIAL_BYTES)) { free(ada); return DIV_ERR_INTERNAL; }
    uint64_t thumb_extra = ((story || write_v13) ? 1u : 0u) + (thumb_rgb ? 8u + (uint64_t)DIV_SIM_THUMB_BYTES : 0u);
    uint64_t osi_extra = story ? 8u + (uint64_t)DIV_SIM_DD1_FLAGS_BYTES + 4u + (uint64_t)osi_len : 0u;
    uint64_t alias_extra = story ? 8u + 4u + (uint64_t)story->alias_count * DIV_SIM_ALIAS_REC_BYTES : 0u;
    uint64_t pending_extra = story ? 8u + 4u + (uint64_t)story->pending_dialog_count * DIV_SIM_PENDING_DLG_REC_BYTES : 0u;
    uint64_t extra_size = 4u + (uint64_t)len + 24u + cleared_total * 8u;
    uint64_t shroud_extra = write_shroud_block ? 8u + 1u + (automap_shroud ? (uint64_t)DIV_SIM_AUTOMAP_BITS_BYTES : 0u) + 4u + (uint64_t)scene_shroud_len : 0u;
    uint64_t eff_extra = has_eff_block ? 12u + (uint64_t)story->pending_effect_count * DIV_SIM_PENDING_EFF_REC_BYTES : 0u;
    uint64_t dk_extra = write_v13 ? 3u + DIV_SIM_DK_FIXED_BYTES + (uint64_t)s->dk_item_count * DIV_SIM_DK_ITEM_BYTES : 0u;
    uint64_t extra_limit = write_v13 ? DIV_SIM_MAX_V13_EXTRA_BYTES : DIV_SIM_MAX_V12_EXTRA_BYTES;
    const uint64_t extra_parts[] = {thumb_extra, osi_extra, alias_extra, pending_extra, shroud_extra, eff_extra, dk_extra};
    for (size_t i = 0u; i < sizeof(extra_parts) / sizeof(extra_parts[0]); ++i) {
        if (extra_size > extra_limit ||
            extra_parts[i] > extra_limit - extra_size) { free(ada); return DIV_ERR_BOUNDS; }
        extra_size += extra_parts[i];
    }
    if (extra_size > UINT32_MAX || extra_size > SIZE_MAX) { free(ada); return DIV_ERR_BOUNDS; }
    size_t extra_len = (size_t)extra_size;
    uint8_t *extra = malloc(extra_len ? extra_len : 1u);
    if (!extra) { free(ada); return DIV_ERR_INTERNAL; }
    put32(extra, (uint32_t)len);
    memcpy(extra+4, ada, len);
    free(ada);
    size_t offset = 4u + len;
    for (uint32_t m=0; m<6u; ++m) { put32(extra+offset, s->cleared_instance_count[m]); offset+=4u; }
    for (uint32_t m=0; m<6u; ++m)
        for (uint32_t i=0; i<s->cleared_instance_count[m]; ++i) { put64(extra+offset, s->cleared_instances[m][i]); offset+=8u; }
    if (story || write_v13) extra[offset++] = thumb_rgb ? 1u : 0u;
    if (thumb_rgb) {
        memcpy(extra + offset, DIV_SIM_THUMB_MAGIC, 8u);
        offset += 8u;
        memcpy(extra + offset, thumb_rgb, DIV_SIM_THUMB_BYTES);
        offset += DIV_SIM_THUMB_BYTES;
    }
    if (write_v13) extra[offset++] = story ? 1u : 0u;
    if (story) {
        memcpy(extra + offset, div_osiris_rt_has_stored_strings(&story->osiris_rt) ?
               DIV_SIM_OSI_MAGIC_V3 : DIV_SIM_OSI_MAGIC_V2, 8u);
        offset += 8u;
        for (uint32_t i = 0u; i < 32u; ++i) { put64(extra + offset, story->dd1_flags[i]); offset += 8u; }
        put32(extra + offset, (uint32_t)osi_len); offset += 4u;
        size_t written = 0u;
        if (div_osiris_rt_serialize(&story->osiris_rt, extra + offset, osi_len, &written) != DIV_OK || written != osi_len) {
            free(extra); return DIV_ERR_INTERNAL;
        }
        offset += osi_len;
        memcpy(extra + offset, DIV_SIM_ALIAS_MAGIC, 8u); offset += 8u;
        put32(extra + offset, story->alias_count); offset += 4u;
        for (uint32_t i = 0u; i < story->alias_count; ++i) {
            const div_story_alias_t *a = &story->aliases[i];
            put32(extra + offset, a->map_id); offset += 4u;
            put32(extra + offset, a->world_instance_id == 0u ? a->entity_id : 0u); offset += 4u;
            put64(extra + offset, a->world_instance_id); offset += 8u;
            put32(extra + offset, a->npc_index); offset += 4u;
            memset(extra + offset, 0, 512u);
            memcpy(extra + offset, a->osiris_name, strlen(a->osiris_name)); offset += 512u;
        }
        memcpy(extra + offset, DIV_SIM_PENDING_DLG_MAGIC, 8u); offset += 8u;
        put32(extra + offset, story->pending_dialog_count); offset += 4u;
        for (uint32_t i = 0u; i < story->pending_dialog_count; ++i) {
            const div_story_pending_dialog_t *d = &story->pending_dialogs[i];
            put32(extra + offset, d->map_id); offset += 4u;
            put32(extra + offset, d->entity_id); offset += 4u;
            put64(extra + offset, d->world_instance_id); offset += 8u;
            put32(extra + offset, d->npc_index); offset += 4u;
            memset(extra + offset, 0, 512u);
            memcpy(extra + offset, d->npc_name, strlen(d->npc_name)); offset += 512u;
            memset(extra + offset, 0, 64u);
            memcpy(extra + offset, d->dialog_name, strlen(d->dialog_name)); offset += 64u;
        }
    }
    if (write_v13) extra[offset++] = write_shroud_block ? 1u : 0u;
    if (write_shroud_block) {
        memcpy(extra + offset, DIV_SIM_SHROUD_MAGIC, 8u); offset += 8u;
        extra[offset++] = automap_shroud ? 1u : 0u;
        if (automap_shroud) {
            uint8_t *bits = extra + offset;
            memset(bits, 0, DIV_SIM_AUTOMAP_BITS_BYTES);
            for (size_t i = 0u; i < DIV_SIM_AUTOMAP_SHROUD_BYTES; ++i)
                if (automap_shroud[i]) bits[i >> 3] |= (uint8_t)(1u << (i & 7u));
            offset += DIV_SIM_AUTOMAP_BITS_BYTES;
        }
        put32(extra + offset, (uint32_t)scene_shroud_len); offset += 4u;
        if (scene_shroud) { memcpy(extra + offset, scene_shroud, scene_shroud_len); offset += scene_shroud_len; }
    }
    if (write_v13) extra[offset++] = has_eff_block ? 1u : 0u;
    if (has_eff_block) {
        memcpy(extra + offset, DIV_SIM_PENDING_EFF_MAGIC, 8u); offset += 8u;
        put32(extra + offset, story->pending_effect_count); offset += 4u;
        for (uint32_t i = 0u; i < story->pending_effect_count; ++i) {
            const div_story_pending_effect_t *e = &story->pending_effects[i];
            extra[offset++] = e->kind; put32(extra + offset, e->map_id); offset += 4u;
            put64(extra + offset, e->world_instance_id); offset += 8u;
            put32(extra + offset, (uint32_t)e->value); offset += 4u;
        }
    }
    if (write_v13) write_dk_chunk(extra + offset, s);
    uint8_t header[52] = {0};
    memcpy(header, "DIVS1\0\0\0", 8);
    uint32_t version = story ? (has_eff_block ? 12u : (has_shroud_block ? 11u : 10u)) : (thumb_rgb ? 7u : 6u);
    put32(header + 8, write_v13 ? 13u : version);
    put32(header + 12, (uint32_t)sizeof p);
    put32(header + 16, (uint32_t)extra_len);
    div_sha256_ctx_t ctx;
    div_sha256_t hash;
    div_sha256_init(&ctx);
    div_sha256_update(&ctx, (const uint8_t *)&p, sizeof p);
    div_sha256_update(&ctx, extra, extra_len);
    div_sha256_final(&ctx, &hash);
    memcpy(header + 20, hash.bytes, 32);

#ifdef _WIN32
    char *tmp_path = malloc(MAX_PATH);
#else
    char *tmp_path = malloc(path_len + 12);
#endif
    if (!tmp_path) {
        free(extra);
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
             fwrite(extra, 1, extra_len, f) == extra_len &&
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
    free(extra);
    return ok ? DIV_OK : DIV_ERR_INVALID;
}
div_status_t div_world_sim_save_file_with_thumb(const div_world_sim_t *s, const div_story_runtime_t *story,
    const char *path, const uint8_t *thumb_rgb, size_t thumb_len)
{ return div_world_sim_save_file_ex(s, story, path, thumb_rgb, thumb_len, NULL, 0u, NULL, 0u); }
div_status_t div_world_sim_save_file(const div_world_sim_t *s, const div_story_runtime_t *story, const char *path)
{ return div_world_sim_save_file_with_thumb(s, story, path, NULL, 0u); }
static bool valid_coord(double v) { return isfinite(v) && fabs(v) <= 1e7; }
/* Caller must pass a zero-initialized or div_world_sim_init()-initialized *s; existing cleared_instances are freed on success. Call div_world_sim_free() when done. */
static div_status_t load_save_internal(div_world_sim_t *s, div_story_runtime_t *story_mut,
    const div_story_runtime_t *story_ro, const char *path, bool allow_symlink, bool probe_only,
    const div_save_file_id_t *skip_ids, size_t skip_id_count, div_save_file_id_t *out_file_id,
    uint8_t *out_thumb_rgb, bool *out_has_thumb, uint8_t out_sha256[32], const uint8_t expected_sha256[32], div_world_sim_shroud_t *out_shroud)
{
    if (out_has_thumb) *out_has_thumb = false;
    if (!s || !path) return DIV_ERR_INVALID;
    FILE *f;
    uint64_t file_size;
#ifdef _WIN32
    HANDLE handle = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                           allow_symlink ? FILE_ATTRIBUTE_NORMAL : FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (handle == INVALID_HANDLE_VALUE) return DIV_ERR_INVALID;
    BY_HANDLE_FILE_INFORMATION info;
    if (GetFileType(handle) != FILE_TYPE_DISK || !GetFileInformationByHandle(handle, &info) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (!allow_symlink && (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))) {
        CloseHandle(handle); return DIV_ERR_INVALID;
    }
    div_save_file_id_t fid = {(uint64_t)info.dwVolumeSerialNumber, (uint64_t)info.nFileIndexHigh, (uint64_t)info.nFileIndexLow};
    if (probe_only && skip_ids) {
        for (size_t i = 0; i < skip_id_count; ++i) {
            if (fid.a == skip_ids[i].a && fid.b == skip_ids[i].b && fid.c == skip_ids[i].c) {
                CloseHandle(handle); return DIV_ERR_INVALID;
            }
        }
    }
    file_size = ((uint64_t)info.nFileSizeHigh << 32) | info.nFileSizeLow;
    int fd = _open_osfhandle((intptr_t)handle, _O_RDONLY | _O_BINARY);
    if (fd < 0) { CloseHandle(handle); return DIV_ERR_INVALID; }
    f = _fdopen(fd, "rb");
    if (!f) { _close(fd); return DIV_ERR_INVALID; }
#else
    int fd = open(path, O_RDONLY | O_NONBLOCK | (allow_symlink ? 0 : O_NOFOLLOW));
    if (fd < 0) return DIV_ERR_INVALID;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0) {
        close(fd); return DIV_ERR_INVALID;
    }
    div_save_file_id_t fid = {(uint64_t)st.st_dev, (uint64_t)st.st_ino, 0u};
    if (probe_only && skip_ids) {
        for (size_t i = 0; i < skip_id_count; ++i) {
            if (fid.a == skip_ids[i].a && fid.b == skip_ids[i].b && fid.c == skip_ids[i].c) {
                close(fd); return DIV_ERR_INVALID;
            }
        }
    }
    file_size = (uint64_t)st.st_size;
    f = fdopen(fd, "rb");
    if (!f) { close(fd); return DIV_ERR_INVALID; }
#endif
    uint8_t *new_automap = NULL, *new_scene_shroud = NULL;
    size_t new_scene_shroud_len = 0u;
    bool new_has_automap = false;
    uint64_t thumb_base = 0u;
    div_osiris_runtime_t *new_osi = NULL;
    div_story_alias_t *new_aliases = NULL;
    uint32_t new_alias_count = 0u;
    div_story_pending_effect_t *new_effects = NULL;
    uint32_t new_effect_count = 0u;
    div_story_pending_dialog_t *new_pending = NULL;
    uint32_t new_pending_count = 0u;
    uint32_t new_pending_cap = 0u;
    uint64_t new_dd1_flags[32] = {0};
    bool v8_has_thumb = false;
    bool v13_has_thumb = false, v13_has_story = false, v13_has_eff = false;
    uint8_t h[52];
    save_payload_t p = {0};
    div_world_sim_t loaded_sim = {0};
    save_payload_v1_t p1;
    save_payload_v2_t p2;
    save_payload_v3_t p3;
    save_payload_v4_t p4;
    save_payload_v5_t p5;
    const uint8_t *ada_ptr = NULL;
    uint8_t *extra = NULL;
    uint64_t *new_cleared[6] = {0};
    uint32_t counts[6] = {0};
    div_status_t status = DIV_ERR_INVALID;
    if (fread(h, 1, sizeof h, f) != sizeof h || memcmp(h, "DIVS1\0\0\0", 8)) goto done;
    uint32_t version = get32(h + 8);
    if (version < 1u || version > 13u || get32(h + 12) != div_world_sim_payload_size(version) ||
        (version == 1u && get32(h + 16) > ADA_MAX) ||
        (version >= 2u && version <= 6u && (get32(h + 16) < 28u ||
         get32(h + 16) > ADA_MAX + 28u + 1048576u * 8u)) ||
        (version == 7u && (get32(h + 16) < 28u + 8u + DIV_SIM_THUMB_BYTES ||
         get32(h + 16) > ADA_MAX + 28u + 1048576u * 8u + 8u + DIV_SIM_THUMB_BYTES)) ||
        (version == 8u && (get32(h + 16) < 28u + 1u + 8u + DIV_SIM_DD1_FLAGS_BYTES + 4u ||
         get32(h + 16) > ADA_MAX + 28u + 1048576u * 8u + 1u + 8u + DIV_SIM_THUMB_BYTES + 8u + DIV_SIM_DD1_FLAGS_BYTES + 4u + DIV_OSI_RT_MAX_SERIAL_BYTES)) ||
        ((version == 9u || version == 10u) && (get32(h + 16) < 28u + 1u + 8u + DIV_SIM_DD1_FLAGS_BYTES + 4u + 8u + 4u + 8u + 4u ||
         (uint64_t)get32(h + 16) > DIV_SIM_MAX_V9_EXTRA_BYTES)) ||
        (version == 11u && (get32(h + 16) < 28u + 1u + 8u + DIV_SIM_DD1_FLAGS_BYTES + 4u + 8u + 4u + 8u + 4u + 8u + 1u + 4u ||
         (uint64_t)get32(h + 16) > DIV_SIM_MAX_V11_EXTRA_BYTES)) ||
        (version == 12u && (get32(h + 16) < 28u + 1u + 8u + DIV_SIM_DD1_FLAGS_BYTES + 4u + 8u + 4u + 8u + 4u + 8u + 1u + 4u + 12u ||
         (uint64_t)get32(h + 16) > DIV_SIM_MAX_V12_EXTRA_BYTES)) ||
        (version == 13u && (get32(h + 16) < 28u + 4u + DIV_SIM_DK_FIXED_BYTES ||
         (uint64_t)get32(h + 16) > DIV_SIM_MAX_V13_EXTRA_BYTES))) goto done;
    uint32_t extra_len = get32(h + 16);
    uint64_t body_len = (uint64_t)get32(h + 12) + (uint64_t)extra_len;
    if (file_size < 52u || body_len != file_size - 52u) goto done;
    extra = malloc(extra_len ? extra_len : 1u);
    if (!extra) {
        status = DIV_ERR_INTERNAL;
        goto done;
    }
    void *payload = version == 1u ? (void *)&p1 : version == 2u ? (void *)&p2 : version == 3u ? (void *)&p3 : version == 4u ? (void *)&p4 : version == 5u ? (void *)&p5 : (void *)&p;
    size_t payload_size = version == 1u ? sizeof p1 : version == 2u ? sizeof p2 : version == 3u ? sizeof p3 : version == 4u ? sizeof p4 : version == 5u ? sizeof p5 : sizeof p;
    size_t read_len = fread(payload, 1, payload_size, f);
    if (read_len != payload_size) goto done;
    read_len = fread(extra, 1, extra_len, f);
    if (read_len != extra_len ||
        fgetc(f) != EOF || ferror(f))
        goto done;
    div_sha256_ctx_t ctx;
    div_sha256_t hash;
    div_sha256_init(&ctx);
    div_sha256_update(&ctx, (const uint8_t *)payload, payload_size);
    div_sha256_update(&ctx, extra, extra_len);
    div_sha256_final(&ctx, &hash);
    if (memcmp(hash.bytes, h + 20, 32)) {
        status = DIV_ERR_CHECKSUM;
        goto done;
    }
    if (expected_sha256 && memcmp(hash.bytes, expected_sha256, 32u) != 0) {
        status = DIV_ERR_CHECKSUM;
        goto done;
    }
    uint32_t len;
    if (version >= 6u) memcpy(&loaded_sim, &p.sim, sizeof(div_world_sim_v6_t));
    if (version == 1u) {
        if (p1.sim.item_count > DIV_SIM_MAX_ITEMS || p1.sim.entity_count > 32u ||
            !valid_bool_byte(&p1.sim.is_bd) || !valid_bool_byte(&p1.sim.dk_joined) ||
            !valid_bool_byte(&p1.sim.paused) || !valid_bool_byte(&p1.sim.pyramid_placed) ||
            !valid_bool_byte(&p1.sim.pending_dialog)) goto done;
        for (uint32_t i = 0; i < p1.sim.item_count; ++i)
            if (!valid_bool_byte(&p1.sim.items[i].equipped)) goto done;
        for (uint32_t i = 0; i < p1.sim.entity_count; ++i)
            if (!valid_bool_byte(&p1.sim.entities[i].alive) || !valid_bool_byte(&p1.sim.entities[i].looted) ||
                !valid_bool_byte(&p1.sim.entities[i].open) || !valid_bool_byte(&p1.sim.entities[i].aggro)) goto done;
        for (uint32_t i = 0; i < DIV_SIM_MAX_PROJ; ++i)
            if (!valid_bool_byte(&p1.sim.projs[i].active)) goto done;
        for (uint32_t i = 0; i < DIV_SIM_MAX_POPUPS; ++i)
            if (!valid_bool_byte(&p1.sim.popups[i].active)) goto done;
#define COPY_V1(field) loaded_sim.field = p1.sim.field
#define COPY_V1_ARRAY(field) memcpy(loaded_sim.field, p1.sim.field, sizeof p1.sim.field)
        COPY_V1(is_bd); COPY_V1(dk_joined); COPY_V1(paused); COPY_V1(party_active);
        loaded_sim.bd_started_joined = p1.sim.is_bd && p1.sim.dk_joined && (p1.sim.spawn_y <= 300.0 * 64.0);
        COPY_V1(x); COPY_V1(y); COPY_V1(dkx); COPY_V1(dky); COPY_V1(spawn_x); COPY_V1(spawn_y);
        COPY_V1(hero_yaw); COPY_V1(dk_yaw); COPY_V1(pyramid_x); COPY_V1(pyramid_y); COPY_V1(pyramid_placed);
        COPY_V1(roof_alpha); COPY_V1(attack_cd); COPY_V1(anim_time); COPY_V1(footstep_timer);
        COPY_V1(kills); COPY_V1(saves_done); COPY_V1(rng_state); COPY_V1(target_entity_id);
        COPY_V1_ARRAY(path_x); COPY_V1_ARRAY(path_y); COPY_V1(path_len); COPY_V1(path_idx);
        COPY_V1(pending_dialog); COPY_V1(pending_dialog_npc); COPY_V1_ARRAY(cmd_queue); COPY_V1(cmd_queue_len);
        COPY_V1(queued_cmd); COPY_V1(queued_entity_id); COPY_V1(queued_x); COPY_V1(queued_y);
        COPY_V1(entity_count); COPY_V1(item_count);
        COPY_V1(hero.hp); COPY_V1(hero.max_hp); COPY_V1(hero.mp); COPY_V1(hero.max_mp);
        COPY_V1(hero.stamina); COPY_V1(hero.level); COPY_V1(hero.xp); COPY_V1(hero.xp_next);
        COPY_V1(hero.str); COPY_V1(hero.agi); COPY_V1(hero.intel); COPY_V1(hero.con);
        COPY_V1(hero.stat_points); COPY_V1(hero.gold); COPY_V1(hero.atk); COPY_V1(hero.def);
        loaded_sim.hero.base_atk = p1.sim.hero.atk; loaded_sim.hero.base_def = p1.sim.hero.def;
        loaded_sim.hero.trade_skill = 1; loaded_sim.hero.lockpick_skill = 1; loaded_sim.hero.pickpocket_skill = 1;
        loaded_sim.doll_max_hp = 60; loaded_sim.doll_hp = 60;
        for (uint32_t i = 0; i < p1.sim.item_count; ++i) {
            loaded_sim.items[i].id = p1.sim.items[i].id; loaded_sim.items[i].kind = p1.sim.items[i].kind;
            memcpy(loaded_sim.items[i].name, p1.sim.items[i].name, sizeof p1.sim.items[i].name);
            loaded_sim.items[i].qty = p1.sim.items[i].qty; loaded_sim.items[i].value = p1.sim.items[i].value;
            loaded_sim.items[i].equipped = p1.sim.items[i].equipped;
        }
        for (uint32_t i = 0; i < DIV_SIM_MAX_PROJ; ++i) {
            loaded_sim.projs[i].active = p1.sim.projs[i].active; loaded_sim.projs[i].kind = p1.sim.projs[i].kind;
            loaded_sim.projs[i].x = p1.sim.projs[i].x; loaded_sim.projs[i].y = p1.sim.projs[i].y;
            loaded_sim.projs[i].vx = p1.sim.projs[i].vx; loaded_sim.projs[i].vy = p1.sim.projs[i].vy;
            loaded_sim.projs[i].tx = p1.sim.projs[i].tx; loaded_sim.projs[i].ty = p1.sim.projs[i].ty;
            loaded_sim.projs[i].damage = p1.sim.projs[i].damage; loaded_sim.projs[i].ttl = p1.sim.projs[i].ttl;
            loaded_sim.projs[i].target_id = p1.sim.projs[i].target_id;
        }
        COPY_V1_ARRAY(popups);
#undef COPY_V1_ARRAY
#undef COPY_V1
        loaded_sim.current_map_or_act = loaded_sim.is_bd ? 1u : 0u;
        loaded_sim.hero_dir8 = loaded_sim.dk_dir8 = 2;
        uint32_t max_v1_id = 0u;
        for (uint32_t i = 0; i < p1.sim.entity_count; ++i)
            if (p1.sim.entities[i].id > max_v1_id) max_v1_id = p1.sim.entities[i].id;
        uint32_t portal_id = max_v1_id + 1u;
        if (!portal_id) { portal_id = 1u; for (uint32_t i = 0; i < p1.sim.entity_count; ++i) if (p1.sim.entities[i].id == portal_id) { ++portal_id; i = UINT32_MAX; } }
        double portal_x = (isfinite(loaded_sim.spawn_x) && loaded_sim.spawn_x <= 1e7 - 48.0) ? (loaded_sim.spawn_x + 48.0) : (loaded_sim.spawn_x - 48.0);
        loaded_sim.entities[0] = (div_sim_entity_t){.id=portal_id, .kind=DIV_ENT_PORTAL, .x=portal_x, .y=loaded_sim.spawn_y, .home_x=portal_x, .home_y=loaded_sim.spawn_y, .alive=true, .dir8=2, .portal_target_map=loaded_sim.is_bd?2u:1u, .portal_tx=-1, .portal_ty=-1};
        snprintf(loaded_sim.entities[0].name, sizeof loaded_sim.entities[0].name, "%s", loaded_sim.is_bd?"Act Portal":"Region Portal");
        loaded_sim.entity_count = p1.sim.entity_count + 1u;
        for (uint32_t i = 0; i < p1.sim.entity_count; ++i) {
            const div_sim_entity_v1_t *src = &p1.sim.entities[i];
            div_sim_entity_t *dst = &loaded_sim.entities[i + 1u];
            dst->world_instance_id = 0;
#define COPY_ENTITY(field) dst->field = src->field
            COPY_ENTITY(id); COPY_ENTITY(kind); memcpy(dst->name, src->name, sizeof src->name);
            COPY_ENTITY(x); COPY_ENTITY(y); COPY_ENTITY(home_x); COPY_ENTITY(home_y); COPY_ENTITY(sprite_id);
            COPY_ENTITY(hp); COPY_ENTITY(max_hp); COPY_ENTITY(atk); COPY_ENTITY(xp_value); COPY_ENTITY(gold_value);
            COPY_ENTITY(alive); COPY_ENTITY(looted); COPY_ENTITY(open); COPY_ENTITY(aggro);
            COPY_ENTITY(attack_cd); COPY_ENTITY(npc_index); dst->dir8 = 2;
            if (!dst->alive && dst->kind == DIV_ENT_ENEMY) dst->anim_state = DIV_ANIM_DIE;
#undef COPY_ENTITY
            if (loaded_sim.is_bd && memchr(dst->name, 0, sizeof dst->name)) {
                const char *dir = NULL;
                if (!strcmp(dst->name, "Bound Spirit") || !strcmp(dst->name, "Temple Watcher")) dir = "Samuel";
                else if (!strcmp(dst->name, "Imp Jailer")) dir = "Imp";
                else if (!strcmp(dst->name, "Temple Skeleton")) dir = "HumanSkeleton";
                else if (!strcmp(dst->name, "Gate Guardian")) { dir = "Gargoyle"; dst->ai_role = DIV_AI_BOSS; }
                if (dir) snprintf(dst->creature_dir, sizeof dst->creature_dir, "%s", dir);
            }
            if (dst->kind == DIV_ENT_PORTAL) {
                dst->portal_target_map = loaded_sim.is_bd ? 2u : 1u;
                dst->portal_tx = -1; dst->portal_ty = -1;
            }
        }
        p.osiris_rules_executed = p1.osiris_rules_executed;
        p.osiris_goals_completed = p1.osiris_goals_completed; p.quest_count = p1.quest_count;
        memcpy(p.quest_ids, p1.quest_ids, sizeof p.quest_ids);
        memcpy(p.quest_states, p1.quest_states, sizeof p.quest_states);
        len = extra_len; ada_ptr = extra;
    } else if (version == 2u) {
        if (p2.sim.item_count > DIV_SIM_MAX_ITEMS || p2.sim.entity_count > DIV_SIM_MAX_ENTITIES ||
            !valid_bool_byte(&p2.sim.is_bd) || !valid_bool_byte(&p2.sim.dk_joined) ||
            !valid_bool_byte(&p2.sim.bd_started_joined) || !valid_bool_byte(&p2.sim.paused) ||
            !valid_bool_byte(&p2.sim.pyramid_placed) || !valid_bool_byte(&p2.sim.pending_dialog) ||
            !valid_bool_byte(&p2.sim.map_transition_pending)) goto done;
        for (uint32_t m = 0; m < 6u; ++m)
            if (!valid_bool_byte(&p2.sim.map_pyramid_placed[m])) goto done;
        for (uint32_t i = 0; i < p2.sim.item_count; ++i)
            if (!valid_bool_byte(&p2.sim.items[i].equipped)) goto done;
        for (uint32_t i = 0; i < p2.sim.entity_count; ++i)
            if (!valid_bool_byte(&p2.sim.entities[i].alive) || !valid_bool_byte(&p2.sim.entities[i].looted) ||
                !valid_bool_byte(&p2.sim.entities[i].open) || !valid_bool_byte(&p2.sim.entities[i].aggro) ||
                !valid_bool_byte(&p2.sim.entities[i].is_merchant)) goto done;
        for (uint32_t i = 0; i < DIV_SIM_MAX_PROJ; ++i)
            if (!valid_bool_byte(&p2.sim.projs[i].active)) goto done;
        for (uint32_t i = 0; i < DIV_SIM_MAX_POPUPS; ++i)
            if (!valid_bool_byte(&p2.sim.popups[i].active)) goto done;
        len = get32(extra);
        if (len > ADA_MAX || 4u + len + 24u > extra_len) goto done;
        size_t offset = 4u + len;
        uint64_t total = 0;
        for (uint32_t m = 0; m < 6u; ++m) {
            if (p2.sim.cleared_instances[m] != NULL || p2.sim.cleared_instance_cap[m] != 0u) goto done;
            counts[m] = get32(extra + offset); offset += 4u;
            if (counts[m] != p2.sim.cleared_instance_count[m]) goto done;
            total += counts[m];
        }
        if (total > 1048576u) goto done;
        uint64_t base_extra = 4u + (uint64_t)len + 24u + total * 8u;
        if (extra_len != base_extra) goto done;
        for (uint32_t m = 0; m < 6u; ++m) {
            if (!probe_only && counts[m]) {
                new_cleared[m] = malloc((size_t)counts[m] * sizeof *new_cleared[m]);
                if (!new_cleared[m]) { status = DIV_ERR_INTERNAL; goto done; }
                for (uint32_t i = 0; i < counts[m]; ++i) { new_cleared[m][i] = get64(extra + offset); offset += 8u; }
            }
        }
#define COPY_V2(field) loaded_sim.field = p2.sim.field
#define COPY_V2_ARRAY(field) memcpy(loaded_sim.field, p2.sim.field, sizeof loaded_sim.field)
        COPY_V2(current_map_or_act); COPY_V2(character_class); COPY_V2(character_gender); COPY_V2(portrait_id);
        COPY_V2(hero_dir8); COPY_V2(hero_anim_state); COPY_V2(dk_dir8); COPY_V2(dk_anim_state);
        COPY_V2(map_transition_pending); COPY_V2(pending_target_map); COPY_V2(pending_target_tx); COPY_V2(pending_target_ty);
        COPY_V2_ARRAY(map_defeated_mask); COPY_V2_ARRAY(map_looted_mask); COPY_V2_ARRAY(map_door_mask);
        COPY_V2_ARRAY(cleared_instance_count);
        COPY_V2_ARRAY(saved_loot_count); COPY_V2_ARRAY(saved_loot_x); COPY_V2_ARRAY(saved_loot_y);
        COPY_V2_ARRAY(saved_enemy_count); COPY_V2_ARRAY(saved_enemy_key); COPY_V2_ARRAY(saved_enemy_hp);
        COPY_V2_ARRAY(saved_enemy_x); COPY_V2_ARRAY(saved_enemy_y);
        COPY_V2_ARRAY(map_pyramid_placed); COPY_V2_ARRAY(map_pyramid_x); COPY_V2_ARRAY(map_pyramid_y);
        COPY_V2(is_bd); COPY_V2(dk_joined); COPY_V2(bd_started_joined); COPY_V2(paused); COPY_V2(party_active);
        COPY_V2(x); COPY_V2(y); COPY_V2(dkx); COPY_V2(dky); COPY_V2(spawn_x); COPY_V2(spawn_y);
        COPY_V2(hero_yaw); COPY_V2(dk_yaw); COPY_V2(pyramid_x); COPY_V2(pyramid_y); COPY_V2(pyramid_placed);
        COPY_V2(roof_alpha); COPY_V2(attack_cd); COPY_V2(anim_time); COPY_V2(footstep_timer);
        COPY_V2(kills); COPY_V2(saves_done); COPY_V2(rng_state); COPY_V2(target_entity_id);
        COPY_V2_ARRAY(path_x); COPY_V2_ARRAY(path_y); COPY_V2(path_len); COPY_V2(path_idx);
        COPY_V2(pending_dialog); COPY_V2(pending_dialog_npc); COPY_V2_ARRAY(cmd_queue); COPY_V2(cmd_queue_len);
        COPY_V2(queued_cmd); COPY_V2(queued_entity_id); COPY_V2(queued_x); COPY_V2(queued_y);
        COPY_V2(hero.hp); COPY_V2(hero.max_hp); COPY_V2(hero.mp); COPY_V2(hero.max_mp);
        COPY_V2(hero.stamina); COPY_V2(hero.level); COPY_V2(hero.xp); COPY_V2(hero.xp_next);
        COPY_V2(hero.str); COPY_V2(hero.agi); COPY_V2(hero.intel); COPY_V2(hero.con);
        COPY_V2(hero.stat_points); COPY_V2(hero.gold); COPY_V2(hero.atk); COPY_V2(hero.def);
        loaded_sim.hero.base_atk = p2.sim.hero.atk; loaded_sim.hero.base_def = p2.sim.hero.def;
        loaded_sim.hero.trade_skill = 1; loaded_sim.hero.lockpick_skill = 1; loaded_sim.hero.pickpocket_skill = 1;
        loaded_sim.doll_max_hp = 60; loaded_sim.doll_hp = 60;
        COPY_V2(item_count); COPY_V2(entity_count); COPY_V2(next_entity_id);
        for (uint32_t i = 0; i < p2.sim.item_count; ++i) {
            loaded_sim.items[i].id = p2.sim.items[i].id; loaded_sim.items[i].kind = p2.sim.items[i].kind;
            memcpy(loaded_sim.items[i].name, p2.sim.items[i].name, sizeof loaded_sim.items[i].name);
            loaded_sim.items[i].qty = p2.sim.items[i].qty; loaded_sim.items[i].value = p2.sim.items[i].value;
            loaded_sim.items[i].equipped = p2.sim.items[i].equipped;
            loaded_sim.items[i].slot = p2.sim.items[i].kind == DIV_ITEM_WEAPON ? 8u : p2.sim.items[i].kind == DIV_ITEM_ARMOR ? 2u : 0u;
        }
        for (uint32_t i = 0; i < p2.sim.entity_count; ++i) {
            const div_sim_entity_v2_t *src = &p2.sim.entities[i];
            div_sim_entity_t *dst = &loaded_sim.entities[i];
            dst->id = src->id; dst->kind = src->kind; dst->world_instance_id = src->world_instance_id;
            memcpy(dst->name, src->name, sizeof dst->name);
            dst->x = src->x; dst->y = src->y; dst->home_x = src->home_x; dst->home_y = src->home_y;
            dst->sprite_id = src->sprite_id; dst->hp = src->hp; dst->max_hp = src->max_hp;
            dst->atk = src->atk; dst->xp_value = src->xp_value; dst->gold_value = src->gold_value;
            dst->alive = src->alive; dst->looted = src->looted; dst->open = src->open; dst->aggro = src->aggro;
            dst->attack_cd = src->attack_cd; dst->npc_index = src->npc_index;
            dst->dir8 = src->dir8; dst->anim_state = src->anim_state; dst->ai_role = src->ai_role; dst->status_mask = src->status_mask;
            dst->anim_timer = src->anim_timer; dst->status_timer = src->status_timer;
            memcpy(dst->creature_dir, src->creature_dir, sizeof dst->creature_dir);
            dst->portal_target_map = src->portal_target_map; dst->portal_tx = src->portal_tx; dst->portal_ty = src->portal_ty;
            dst->is_merchant = src->is_merchant; dst->lock_level = src->lock_level;
        }
        for (uint32_t i = 0; i < DIV_SIM_MAX_PROJ; ++i) {
            loaded_sim.projs[i].active = p2.sim.projs[i].active; loaded_sim.projs[i].kind = p2.sim.projs[i].kind;
            loaded_sim.projs[i].x = p2.sim.projs[i].x; loaded_sim.projs[i].y = p2.sim.projs[i].y;
            loaded_sim.projs[i].vx = p2.sim.projs[i].vx; loaded_sim.projs[i].vy = p2.sim.projs[i].vy;
            loaded_sim.projs[i].tx = p2.sim.projs[i].tx; loaded_sim.projs[i].ty = p2.sim.projs[i].ty;
            loaded_sim.projs[i].damage = p2.sim.projs[i].damage; loaded_sim.projs[i].ttl = p2.sim.projs[i].ttl;
            loaded_sim.projs[i].target_id = p2.sim.projs[i].target_id;
        }
        COPY_V2_ARRAY(popups);
#undef COPY_V2_ARRAY
#undef COPY_V2
        p.osiris_rules_executed = p2.osiris_rules_executed;
        p.osiris_goals_completed = p2.osiris_goals_completed; p.quest_count = p2.quest_count;
        memcpy(p.quest_ids, p2.quest_ids, sizeof p.quest_ids);
        memcpy(p.quest_states, p2.quest_states, sizeof p.quest_states);
        ada_ptr = extra + 4;
    } else {
    if (version == 3u) {
        /* Copy identical v3 prefix into loaded_sim and initialize v4/v5 defaults. */
        memcpy(&loaded_sim, &p3.sim, sizeof p3.sim);
        p.osiris_rules_executed = p3.osiris_rules_executed;
        p.osiris_goals_completed = p3.osiris_goals_completed;
        p.quest_count = p3.quest_count;
        memcpy(p.quest_ids, p3.quest_ids, sizeof p.quest_ids);
        memcpy(p.quest_states, p3.quest_states, sizeof p.quest_states);
        loaded_sim.dk_hero = (div_sim_hero_t){115,115,50,50,100,1,0,200,14,9,8,13,0,0,16,7,12,5,0,0,0,0};
        loaded_sim.skill_points = 3;
    } else if (version == 4u) {
        /* Copy identical v4 prefix into loaded_sim and initialize v5 defaults (0). */
        memcpy(&loaded_sim, &p4.sim, sizeof p4.sim);
        p.osiris_rules_executed = p4.osiris_rules_executed;
        p.osiris_goals_completed = p4.osiris_goals_completed;
        p.quest_count = p4.quest_count;
        memcpy(p.quest_ids, p4.quest_ids, sizeof p.quest_ids);
        memcpy(p.quest_states, p4.quest_states, sizeof p.quest_states);
    }
if (version == 5u) {
    memcpy(&loaded_sim, &p5.sim, sizeof p5.sim);
    p.osiris_rules_executed = p5.osiris_rules_executed;
    p.osiris_goals_completed = p5.osiris_goals_completed;
    p.quest_count = p5.quest_count;
    memcpy(p.quest_ids, p5.quest_ids, sizeof p.quest_ids);
    memcpy(p.quest_states, p5.quest_states, sizeof p.quest_states);
}
if (version >= 3u && version <= 5u) {
    for (uint32_t i = 0; i < loaded_sim.item_count && i < DIV_SIM_MAX_ITEMS; ++i)
        if (loaded_sim.items[i].charm_bonus > 20u) loaded_sim.items[i].charm_bonus = 20u;
}
if (version >= 6u) {
    if (!valid_v6_inventory(&loaded_sim)) goto done;
}
    if (!isfinite(loaded_sim.day_phase) || loaded_sim.day_phase < 0.0f || loaded_sim.day_phase > 1.0f ||
        loaded_sim.shroud_explored_count > 128u * 256u) goto done;
    if (loaded_sim.item_count > DIV_SIM_MAX_ITEMS || loaded_sim.entity_count > DIV_SIM_MAX_ENTITIES ||
        loaded_sim.merchant_item_count > DIV_SIM_MAX_MERCHANT_ITEMS ||
        !valid_bool_byte(&loaded_sim.in_battlefield) || !valid_bool_byte(&loaded_sim.game_over) ||
        loaded_sim.doll_class > DIV_DOLL_ROGUE || !valid_coord(loaded_sim.bf_return_x) || !valid_coord(loaded_sim.bf_return_y) ||
        !valid_f32(loaded_sim.haste_timer) || !valid_f32(loaded_sim.warcry_timer) ||
        loaded_sim.bf_floor > 10000u || loaded_sim.skill_points < 0 || loaded_sim.skill_points > 10000 ||
        !valid_bool_byte(&loaded_sim.is_bd) || !valid_bool_byte(&loaded_sim.dk_joined) ||
        !valid_bool_byte(&loaded_sim.bd_started_joined) || !valid_bool_byte(&loaded_sim.paused) ||
        !valid_bool_byte(&loaded_sim.pyramid_placed) || !valid_bool_byte(&loaded_sim.pending_dialog) ||
        !valid_bool_byte(&loaded_sim.map_transition_pending) || !valid_bool_byte(&loaded_sim.doll_active)) goto done;
    for (uint32_t m = 0; m < 6u; ++m)
        if (!valid_bool_byte(&loaded_sim.map_pyramid_placed[m])) goto done;
    for (uint32_t i = 0; i < loaded_sim.item_count; ++i)
        if (!valid_bool_byte(&loaded_sim.items[i].equipped)) goto done;
    for (uint32_t i = 0; i < loaded_sim.merchant_item_count; ++i)
        if (!valid_bool_byte(&loaded_sim.merchant_items[i].equipped) || !memchr(loaded_sim.merchant_items[i].name, '\0', sizeof loaded_sim.merchant_items[i].name)) goto done;
    for (uint32_t i = 0; i < loaded_sim.entity_count; ++i)
        if (!valid_bool_byte(&loaded_sim.entities[i].alive) || !valid_bool_byte(&loaded_sim.entities[i].looted) ||
            !valid_bool_byte(&loaded_sim.entities[i].open) || !valid_bool_byte(&loaded_sim.entities[i].aggro) ||
            !valid_bool_byte(&loaded_sim.entities[i].is_merchant)) goto done;
    for (uint32_t i = 0; i < DIV_SIM_MAX_PROJ; ++i)
        if (!valid_bool_byte(&loaded_sim.projs[i].active) || !valid_bool_byte(&loaded_sim.projs[i].from_enemy)) goto done;
    for (uint32_t i = 0; i < DIV_SIM_MAX_POPUPS; ++i)
        if (!valid_bool_byte(&loaded_sim.popups[i].active)) goto done;
    for (uint32_t i = 0; i < DIV_SIM_MAX_FX; ++i)
        if (!valid_bool_byte(&loaded_sim.fx[i].active)) goto done;
    if (!valid_coord(loaded_sim.doll_x) || !valid_coord(loaded_sim.doll_y) ||
        !valid_f32(loaded_sim.hero_status_timer) || !valid_f32(loaded_sim.status_tick_accum) || !valid_f32(loaded_sim.doll_attack_cd)) goto done;
    len = get32(extra);
    if (len > ADA_MAX || 4u + len + 24u > extra_len) goto done;
    size_t offset = 4u + len;
    uint64_t total = 0;
    for (uint32_t m=0; m<6u; ++m) {
        if (loaded_sim.cleared_instances[m] != NULL || loaded_sim.cleared_instance_cap[m] != 0u) goto done;
        counts[m] = get32(extra + offset); offset += 4u;
        if (counts[m] != loaded_sim.cleared_instance_count[m]) goto done;
        total += counts[m];
    }
    if (total > 1048576u) goto done;
        uint64_t base_extra = 4u + (uint64_t)len + 24u + total * 8u;
        thumb_base = base_extra;
        if ((version <= 6u && extra_len != base_extra) ||
            (version == 7u && (extra_len != base_extra + 8u + DIV_SIM_THUMB_BYTES ||
             memcmp(extra + base_extra, DIV_SIM_THUMB_MAGIC, 8u) != 0))) goto done;
        if (version >= 8u) {
            if (base_extra >= extra_len || (version != 13u && !story_ro)) goto done;
            uint8_t ht = extra[base_extra];
            if (ht > 1u) goto done;
            size_t cur = (size_t)base_extra + 1u;
            if (ht == 1u) {
                if (extra_len - cur < 8u + DIV_SIM_THUMB_BYTES ||
                    memcmp(extra + cur, DIV_SIM_THUMB_MAGIC, 8u) != 0) goto done;
                thumb_base = cur;
                v8_has_thumb = version <= 12u;
                v13_has_thumb = version == 13u;
                cur += 8u + DIV_SIM_THUMB_BYTES;
            }
            if (version == 13u) {
                if (cur == extra_len) goto done;
                uint8_t hs = extra[cur++];
                if (hs > 1u || (hs && !story_ro)) goto done;
                v13_has_story = hs != 0u;
            }
            if (version <= 12u || v13_has_story) {
                if (extra_len - cur < 8u + DIV_SIM_DD1_FLAGS_BYTES + 4u) goto done;
                div_status_t (*deserialize_osi)(div_osiris_runtime_t *, const uint8_t *, size_t);
                if (version <= 9u) {
                    if (memcmp(extra + cur, DIV_SIM_OSI_MAGIC_V1, 8u) != 0) goto done;
                    deserialize_osi = div_osiris_rt_deserialize_v1;
                } else if (memcmp(extra + cur, DIV_SIM_OSI_MAGIC_V2, 8u) == 0) {
                    deserialize_osi = div_osiris_rt_deserialize_v2;
                } else if (memcmp(extra + cur, DIV_SIM_OSI_MAGIC_V3, 8u) == 0) {
                    deserialize_osi = div_osiris_rt_deserialize_v3;
                } else {
                    goto done;
                }
                cur += 8u;
                for (uint32_t i = 0u; i < 32u; ++i) { new_dd1_flags[i] = get64(extra + cur); cur += 8u; }
                uint32_t osi_len = get32(extra + cur); cur += 4u;
                if (osi_len > DIV_OSI_RT_MAX_SERIAL_BYTES || extra_len - cur < osi_len ||
                    (version == 8u && extra_len - cur != osi_len)) goto done;
                if (!probe_only) {
                    new_osi = calloc(1u, sizeof(*new_osi));
                    if (!new_osi) { status = DIV_ERR_INTERNAL; goto done; }
                }
                if (deserialize_osi(probe_only ? NULL : new_osi, extra + cur, osi_len) != DIV_OK) goto done;
                if (version >= 9u) {
                    cur += osi_len;
                    if (extra_len - cur < 12u || memcmp(extra + cur, DIV_SIM_ALIAS_MAGIC, 8u) != 0) goto done;
                    uint32_t ac = get32(extra + cur + 8u); cur += 12u;
                    if (ac > DIV_STORY_MAX_ALIASES || extra_len - cur < (uint64_t)ac * DIV_SIM_ALIAS_REC_BYTES) goto done;
                    if (ac) {
                        new_aliases = calloc(ac, sizeof *new_aliases);
                        if (!new_aliases) { status = DIV_ERR_INTERNAL; goto done; }
                    }
                    new_alias_count = ac;
                    for (uint32_t i = 0u; i < ac; ++i) {
                        div_story_alias_t *a = &new_aliases[i];
                        a->map_id = get32(extra + cur); cur += 4u;
                        a->entity_id = get32(extra + cur); cur += 4u;
                        a->world_instance_id = get64(extra + cur); cur += 8u;
                        a->npc_index = get32(extra + cur); cur += 4u;
                        if (a->world_instance_id != 0u) a->entity_id = 0u;
                        const uint8_t *oname = extra + cur; cur += 512u;
                        if (!oname[0] || !memchr(oname, '\0', 512u)) goto done;
                        memcpy(a->osiris_name, oname, 512u);
                        for (uint32_t j = 0u; j < i; ++j) {
                            if (a->map_id == new_aliases[j].map_id &&
                                a->entity_id == new_aliases[j].entity_id &&
                                a->world_instance_id == new_aliases[j].world_instance_id &&
                                a->npc_index == new_aliases[j].npc_index) goto done;
                        }
                    }
                    if (extra_len - cur < 12u || memcmp(extra + cur, DIV_SIM_PENDING_DLG_MAGIC, 8u) != 0) goto done;
                    uint32_t pc = get32(extra + cur + 8u); cur += 12u;
                    if (pc > DIV_STORY_MAX_PENDING_DIALOGS ||
                        pc > (extra_len - cur) / DIV_SIM_PENDING_DLG_REC_BYTES ||
                        (version < 11u && extra_len - cur != (uint64_t)pc * DIV_SIM_PENDING_DLG_REC_BYTES)) goto done;
                    if (pc) {
                        new_pending = calloc(pc, sizeof *new_pending);
                        if (!new_pending) { status = DIV_ERR_INTERNAL; goto done; }
                        new_pending_cap = pc;
                    }
                    new_pending_count = pc;
                    for (uint32_t i = 0u; i < pc; ++i) {
                        div_story_pending_dialog_t *d = &new_pending[i];
                        d->map_id = get32(extra + cur); cur += 4u;
                        d->entity_id = get32(extra + cur); cur += 4u;
                        d->world_instance_id = get64(extra + cur); cur += 8u;
                        d->npc_index = get32(extra + cur); cur += 4u;
                        const uint8_t *npc_name = extra + cur; cur += 512u;
                        const uint8_t *dialog_name = extra + cur; cur += 64u;
                        if (!npc_name[0] || !memchr(npc_name, '\0', 512u) ||
                            !memchr(dialog_name, '\0', 64u)) goto done;
                        memcpy(d->npc_name, npc_name, 512u);
                        memcpy(d->dialog_name, dialog_name, 64u);
                    }
                }
            }
            bool read_shroud = version == 11u || version == 12u;
            if (version == 13u) {
                if (cur == extra_len) goto done;
                uint8_t hsh = extra[cur++];
                if (hsh > 1u || (hsh && !v13_has_story)) goto done;
                read_shroud = hsh != 0u;
            }
            if (read_shroud) {
                if (extra_len - cur < 8u + 1u + 4u || memcmp(extra + cur, DIV_SIM_SHROUD_MAGIC, 8u) != 0) goto done;
                cur += 8u;
                uint8_t has_am = extra[cur++];
                if (has_am > 1u) goto done;
                if (has_am) {
                    if (extra_len - cur < DIV_SIM_AUTOMAP_BITS_BYTES) goto done;
                    if (!probe_only && out_shroud) {
                        new_automap = calloc(1u, DIV_SIM_AUTOMAP_SHROUD_BYTES);
                        if (!new_automap) { status = DIV_ERR_INTERNAL; goto done; }
                        for (size_t i = 0u; i < DIV_SIM_AUTOMAP_SHROUD_BYTES; ++i)
                            new_automap[i] = (uint8_t)((extra[cur + (i >> 3)] >> (i & 7u)) & 1u);
                        new_has_automap = true;
                    }
                    cur += DIV_SIM_AUTOMAP_BITS_BYTES;
                }
                if (extra_len - cur < 4u) goto done;
                uint32_t slen = get32(extra + cur); cur += 4u;
                if ((slen != 0u && slen != DIV_SIM_SCENE_SHROUD_BYTES) || extra_len - cur < slen || (version == 11u && extra_len - cur != slen)) goto done;
                if (slen) {
                    if (extra[cur] != 1u) goto done;
                    if (!probe_only && out_shroud) {
                        new_scene_shroud = malloc(slen);
                        if (!new_scene_shroud) { status = DIV_ERR_INTERNAL; goto done; }
                        memcpy(new_scene_shroud, extra + cur, slen);
                        new_scene_shroud_len = slen;
                    }
                }
                cur += slen;
            }
            if (version == 13u) {
                if (cur == extra_len) goto done;
                uint8_t hef = extra[cur++];
                if (hef > 1u || (hef && !v13_has_story)) goto done;
                v13_has_eff = hef != 0u;
            }
            if (version == 12u || v13_has_eff) {
                if (extra_len - cur < 12u || memcmp(extra + cur, DIV_SIM_PENDING_EFF_MAGIC, 8u) != 0) goto done;
                uint32_t ec = get32(extra + cur + 8u); cur += 12u;
                if (!ec || ec > DIV_STORY_MAX_PENDING_EFFECTS ||
                    ec > (extra_len - cur) / DIV_SIM_PENDING_EFF_REC_BYTES ||
                    (version == 12u && extra_len - cur != (uint64_t)ec * DIV_SIM_PENDING_EFF_REC_BYTES)) goto done;
                new_effects = calloc(ec, sizeof *new_effects);
                if (!new_effects) { status = DIV_ERR_INTERNAL; goto done; }
                new_effect_count = ec;
                for (uint32_t i = 0u; i < ec; ++i) {
                    new_effects[i].kind = extra[cur++];
                    new_effects[i].map_id = get32(extra + cur); cur += 4u;
                    new_effects[i].world_instance_id = get64(extra + cur); cur += 8u;
                    new_effects[i].value = wire_i32(get32(extra + cur)); cur += 4u;
                }
                div_status_t eff_st = validate_pending_effects(new_effects, ec, loaded_sim.is_bd);
                if (eff_st != DIV_OK) { status = eff_st; goto done; }
            }
            if ((version >= 9u && version <= 12u) || v13_has_story) {
                div_status_t pd_st = validate_pending_dialogs(new_pending, new_pending_count);
                if (pd_st != DIV_OK) { status = pd_st; goto done; }
                if (!probe_only && story_mut && new_pending_count > 0u) {
                    pd_st = canonicalize_dedup_pending_dialogs(story_mut, new_pending, &new_pending_count);
                    if (pd_st != DIV_OK) { status = pd_st; goto done; }
                }
            }
            if (version == 13u && !read_dk_chunk(&loaded_sim, extra + cur, extra_len - cur)) goto done;
        }
    for (uint32_t m=0; m<6u; ++m) {
        if (!probe_only && counts[m]) {
            new_cleared[m] = malloc((size_t)counts[m] * sizeof *new_cleared[m]);
            if (!new_cleared[m]) { status = DIV_ERR_INTERNAL; goto done; }
            for (uint32_t i=0; i<counts[m]; ++i) { new_cleared[m][i] = get64(extra + offset); offset += 8u; }
        }
    }
    ada_ptr = extra + 4;
    }
    if (loaded_sim.is_bd != s->is_bd) goto done;
    if (version <= 2u) loaded_sim.dk_hero = (div_sim_hero_t){115,115,50,50,100,1,0,200,14,9,8,13,0,0,16,7,12,5,0,0,0,0};
    if (version <= 12u && loaded_sim.is_bd) init_bd_dk_starter(&loaded_sim);
    if (loaded_sim.cmd_queue_len > DIV_SIM_MAX_CMD_QUEUE) goto done;
    if (version <= 12u) {
        for (uint32_t q = 0u; q < loaded_sim.cmd_queue_len; ++q) {
            uint32_t qcmd = loaded_sim.cmd_queue[q].cmd;
            if (qcmd != DIV_CMD_MOVE) loaded_sim.cmd_queue[q].x = 0.0;
            if (loaded_sim.is_bd && loaded_sim.dk_joined && loaded_sim.party_active == 1u &&
                (qcmd == DIV_CMD_FIREBALL || qcmd == DIV_CMD_HEAL || qcmd == DIV_CMD_USE_ITEM ||
                 qcmd == DIV_CMD_USE_POTION || qcmd == DIV_CMD_LOOT_ALL))
                loaded_sim.cmd_queue[q].x = 2.0;
            if (qcmd == DIV_CMD_INTERACT)
                loaded_sim.cmd_queue[q].x = (loaded_sim.is_bd && loaded_sim.dk_joined && loaded_sim.party_active == 1u) ? 2.0 : 1.0;
        }
        if (loaded_sim.cmd_queue_len > 0u) {
            loaded_sim.queued_x = loaded_sim.cmd_queue[0].x;
        }
    }
    if (loaded_sim.is_bd && !valid_dk_state(&loaded_sim)) goto done;
    if (loaded_sim.is_bd ? (loaded_sim.current_map_or_act < 1u || loaded_sim.current_map_or_act > 5u) : loaded_sim.current_map_or_act > 4u) goto done;
    if (loaded_sim.is_bd && loaded_sim.current_map_or_act >= 2u && !loaded_sim.dk_joined) goto done;
    for (uint32_t m = 0; m < 6u; ++m) {
        if (loaded_sim.saved_loot_count[m] > DIV_SIM_MAX_SAVED_LOOT) goto done;
        if (loaded_sim.saved_enemy_count[m] > DIV_SIM_MAX_SAVED_ENEMIES) goto done;
        for (uint32_t i=0; i<loaded_sim.saved_enemy_count[m]; ++i)
            if (loaded_sim.saved_enemy_hp[m][i] < 0 || loaded_sim.saved_enemy_hp[m][i] > 1000000 ||
                !valid_f32(loaded_sim.saved_enemy_x[m][i]) || !valid_f32(loaded_sim.saved_enemy_y[m][i])) goto done;
        if (!valid_coord(loaded_sim.map_pyramid_x[m]) || !valid_coord(loaded_sim.map_pyramid_y[m])) goto done;
        for (uint32_t i=0; i<loaded_sim.saved_loot_count[m]; ++i)
            if (!valid_f32(loaded_sim.saved_loot_x[m][i]) || !valid_f32(loaded_sim.saved_loot_y[m][i])) goto done;
    }
    if (loaded_sim.item_count > DIV_SIM_MAX_ITEMS || loaded_sim.entity_count > DIV_SIM_MAX_ENTITIES ||
        loaded_sim.cmd_queue_len > DIV_SIM_MAX_CMD_QUEUE || loaded_sim.path_len > DIV_SIM_MAX_PATH || loaded_sim.path_idx > loaded_sim.path_len ||
        p.quest_count > DIV_STORY_MAX_QUESTS ||
        (story_ro && (story_ro->quest_count > DIV_STORY_MAX_QUESTS || p.quest_count > story_ro->quest_count)) ||
        (!story_ro && len) ||
        (version == 13u && !v13_has_story && (len != 0u || p.quest_count != 0u)))
        goto done;
    uint32_t max_id = 0u;
    for (uint32_t i = 0; i < loaded_sim.entity_count; ++i)
        if (loaded_sim.entities[i].id > max_id) max_id = loaded_sim.entities[i].id;
    if (!loaded_sim.next_entity_id || loaded_sim.next_entity_id <= max_id)
        loaded_sim.next_entity_id = max_id + 1u ? max_id + 1u : 1u;
    for (uint32_t i = 0; i < p.quest_count; ++i)
        if (p.quest_states[i] > DIV_QUEST_COMPLETED) goto done;
    for (uint32_t i = 0; i < DIV_SIM_MAX_SKILLS; ++i)
        if (loaded_sim.skill_levels[i] > 5u || !valid_f32(loaded_sim.skill_cds[i])) goto done;
    for (uint32_t i = 0; i < loaded_sim.item_count; ++i)
        if (!memchr(loaded_sim.items[i].name, '\0', sizeof loaded_sim.items[i].name) ||
            loaded_sim.items[i].slot >= 10u || loaded_sim.items[i].durability < 0 || loaded_sim.items[i].max_durability < 0) goto done;
    for (uint32_t i = 0; i < loaded_sim.entity_count; ++i)
        if (!memchr(loaded_sim.entities[i].name, '\0', sizeof loaded_sim.entities[i].name)) goto done;
    for (uint32_t i = 0; i < DIV_SIM_MAX_POPUPS; ++i)
        if (!memchr(loaded_sim.popups[i].text, '\0', sizeof loaded_sim.popups[i].text)) goto done;
    if (!valid_coord(loaded_sim.x) || !valid_coord(loaded_sim.y) || !valid_coord(loaded_sim.dkx) ||
        !valid_coord(loaded_sim.dky) || !valid_coord(loaded_sim.spawn_x) || !valid_coord(loaded_sim.spawn_y) ||
        !valid_coord(loaded_sim.pyramid_x) || !valid_coord(loaded_sim.pyramid_y) ||
        !valid_coord(loaded_sim.queued_x) || !valid_coord(loaded_sim.queued_y) ||
        !valid_f32(loaded_sim.hero_yaw) || !valid_f32(loaded_sim.dk_yaw) || !valid_f32(loaded_sim.anim_time) ||
        !valid_f32(loaded_sim.attack_cd) || !valid_f32(loaded_sim.footstep_timer) ||
        !isfinite(loaded_sim.roof_alpha) || loaded_sim.roof_alpha < 0.0f || loaded_sim.roof_alpha > 1.0f ||
        loaded_sim.hero_dir8 > 7 || loaded_sim.dk_dir8 > 7 || loaded_sim.hero_anim_state > DIV_ANIM_DIE || loaded_sim.dk_anim_state > DIV_ANIM_DIE || loaded_sim.party_active > 1u || (!loaded_sim.dk_joined && loaded_sim.party_active != 0u) ||
        loaded_sim.hero.hp < 0 || loaded_sim.hero.mp < 0 || loaded_sim.hero.xp < 0 ||
        loaded_sim.hero.level < 1 || loaded_sim.hero.stat_points < 0 || loaded_sim.hero.max_hp <= 0 ||
        loaded_sim.hero.max_mp <= 0 || loaded_sim.hero.xp_next <= 0 ||
        loaded_sim.hero.max_hp > 1000000 || loaded_sim.hero.max_mp > 1000000 ||
        loaded_sim.hero.hp > loaded_sim.hero.max_hp || loaded_sim.hero.mp > loaded_sim.hero.max_mp ||
        loaded_sim.hero.xp > 100000000 || loaded_sim.hero.xp_next > 100000000 ||
        loaded_sim.hero.gold < 0 || loaded_sim.hero.gold > 100000000 ||
        loaded_sim.hero.atk < 0 || loaded_sim.hero.atk > 100000 ||
        loaded_sim.hero.def < 0 || loaded_sim.hero.def > 100000) goto done;
    for (uint32_t i = 0; i < loaded_sim.cmd_queue_len; ++i)
        if (!valid_coord(loaded_sim.cmd_queue[i].x) || !valid_coord(loaded_sim.cmd_queue[i].y)) goto done;
    for (uint32_t i = 0; i < loaded_sim.path_len; ++i)
        if (!valid_coord(loaded_sim.path_x[i]) || !valid_coord(loaded_sim.path_y[i])) goto done;
    for (uint32_t i = 0; i < loaded_sim.entity_count; ++i) {
        const div_sim_entity_t *e = &loaded_sim.entities[i];
        if (!valid_coord(e->x) || !valid_coord(e->y) || !valid_coord(e->home_x) ||
            !valid_coord(e->home_y) || !valid_f32(e->attack_cd) ||
            !valid_f32(e->anim_timer) || !valid_f32(e->status_timer) || e->dir8 > 7 ||
            e->anim_state > DIV_ANIM_DIE || e->ai_role > DIV_AI_BOSS ||
            e->xp_value < 0 || e->xp_value > 1000000 ||
            e->gold_value < 0 || e->gold_value > 1000000 ||
            e->max_hp < 0 || e->max_hp > 1000000 || e->hp < 0 || e->hp > e->max_hp ||
            e->atk < 0 || e->atk > 100000 ||
            !memchr(e->creature_dir, 0, sizeof e->creature_dir)) goto done;
    }
    for (uint32_t i = 0; i < DIV_SIM_MAX_PROJ; ++i) {
        const div_sim_proj_t *v = &loaded_sim.projs[i];
        if (v->active && (!valid_coord(v->x) || !valid_coord(v->y) || !valid_coord(v->vx) ||
            !valid_coord(v->vy) || !valid_coord(v->tx) || !valid_coord(v->ty) || !valid_f32(v->ttl))) goto done;
    }
    for (uint32_t i = 0; i < DIV_SIM_MAX_POPUPS; ++i) {
        const div_sim_popup_t *v = &loaded_sim.popups[i];
        if (v->active && (!valid_coord(v->x) || !valid_coord(v->y) || !valid_f32(v->ttl))) goto done;
    }
    if (probe_only) {
        if (len && div_ada_validate_snapshot(ada_ptr, len) != DIV_OK) goto done;
        status = DIV_OK;
        if (version == 7u || ((version >= 8u && version <= 12u) && v8_has_thumb) || v13_has_thumb) {
            if (out_thumb_rgb) memcpy(out_thumb_rgb, extra + thumb_base + 8u, DIV_SIM_THUMB_BYTES);
            if (out_has_thumb) *out_has_thumb = true;
        }
        goto done;
    }
    if (len && div_ada_restore_snapshot(ada_ptr, len) != DIV_OK) goto done;
    div_world_sim_free(s);
    *s = loaded_sim;
    for (uint32_t m=0; m<6u; ++m) { s->cleared_instances[m]=new_cleared[m]; s->cleared_instance_cap[m]=counts[m]; new_cleared[m]=NULL; }
    if (story_mut) {
        if (version == 12u || v13_has_eff) {
            free(story_mut->pending_effects);
            story_mut->pending_effects = new_effects;
            story_mut->pending_effect_count = new_effect_count;
            story_mut->pending_effect_cap = new_effect_count;
            new_effects = NULL;
        } else div_story_runtime_clear_pending_effects(story_mut);
        if ((version >= 8u && version <= 12u) || v13_has_story) {
            story_mut->osiris_rt = *new_osi;
            memcpy(story_mut->dd1_flags, new_dd1_flags, sizeof(story_mut->dd1_flags));
        } else {
            div_osiris_rt_init(&story_mut->osiris_rt);
            memset(story_mut->dd1_flags, 0, sizeof(story_mut->dd1_flags));
        }
        if ((version >= 9u && version <= 12u) || v13_has_story) {
            free(story_mut->aliases);
            story_mut->aliases = new_aliases;
            story_mut->alias_count = new_alias_count;
            story_mut->alias_cap = new_alias_count;
            new_aliases = NULL;
            new_alias_count = 0u;
            free(story_mut->pending_dialogs);
            story_mut->pending_dialogs = new_pending;
            story_mut->pending_dialog_count = new_pending_count;
            story_mut->pending_dialog_cap = new_pending_cap;
            ++story_mut->pending_dialog_gen;
            new_pending = NULL;
        } else {
            div_story_runtime_clear_aliases(story_mut);
            div_story_runtime_clear_pending_dialogs(story_mut);
        }
        story_mut->osiris_rules_executed = p.osiris_rules_executed;
        story_mut->osiris_goals_completed = 0;
        for (uint32_t g = 1; g <= 4; ++g) {
            uint32_t state = 0;
            if (div_ada_osiris_goal_state(g, &state) == DIV_OK && state == DIV_OSIRIS_GOAL_COMPLETED) ++story_mut->osiris_goals_completed;
        }
        for (uint32_t i = 0; i < p.quest_count; ++i) {
            for (uint32_t j = 0; j < story_mut->quest_count; ++j) {
                if (story_mut->quests[j].id == p.quest_ids[i]) {
                    story_mut->quests[j].state = p.quest_states[i];
                    break;
                }
            }
        }
    }
    if (!probe_only && out_shroud) {
        out_shroud->has_automap = new_has_automap;
        if (new_has_automap && new_automap) memcpy(out_shroud->automap, new_automap, DIV_SIM_AUTOMAP_SHROUD_BYTES);
        else memset(out_shroud->automap, 0, DIV_SIM_AUTOMAP_SHROUD_BYTES);
        free(out_shroud->scene_shroud);
        out_shroud->scene_shroud = new_scene_shroud;
        out_shroud->scene_shroud_len = new_scene_shroud_len;
        new_scene_shroud = NULL;
    }
    sync_bd_soulforge_ada_only(s);
    status = DIV_OK;
done:
    if (probe_only && status == DIV_OK && out_file_id) *out_file_id = fid;
    if (probe_only && status == DIV_OK && out_sha256 != NULL) memcpy(out_sha256, hash.bytes, 32u);
    for (uint32_t m=0; m<6u; ++m) free(new_cleared[m]);
    free(new_scene_shroud);
    free(new_automap);
    free(new_osi);
    free(new_aliases);
    free(new_pending);
    free(new_effects);
    free(extra);
    fclose(f);
    return status;
}

div_status_t div_world_sim_load_file_ex(div_world_sim_t *s, div_story_runtime_t *story, const char *path, bool allow_symlink, const uint8_t expected_sha256[32])
{ return div_world_sim_load_file_with_shroud(s, story, path, allow_symlink, expected_sha256, NULL); }

div_status_t div_world_sim_load_file_with_shroud(div_world_sim_t *s, div_story_runtime_t *story,
    const char *path, bool allow_symlink, const uint8_t expected_sha256[32], div_world_sim_shroud_t *out_shroud)
{ return load_save_internal(s, story, story, path, allow_symlink, false, NULL, 0u, NULL, NULL, NULL, NULL, expected_sha256, out_shroud); }

div_status_t div_world_sim_probe_save_file(bool expected_is_bd, const div_story_runtime_t *story,
    const char *path, bool allow_symlink, const div_save_file_id_t *skip_ids, size_t skip_id_count,
    div_save_file_id_t *out_file_id, uint8_t *out_thumb_rgb, bool *out_has_thumb, uint8_t out_sha256[32])
{
    if (out_has_thumb) *out_has_thumb = false;
    div_world_sim_t *tmp = calloc(1, sizeof *tmp);
    if (!tmp) return DIV_ERR_INTERNAL;
    tmp->is_bd = expected_is_bd;
    div_status_t status = load_save_internal(tmp, NULL, story, path, allow_symlink, true, skip_ids, skip_id_count, out_file_id, out_thumb_rgb, out_has_thumb, out_sha256, NULL, NULL);
    free(tmp);
    return status;
}

uint8_t div_world_sim_dir8_from_vec(double dx, double dy)
{
    if (!isfinite(dx) || !isfinite(dy) || (dx == 0 && dy == 0)) return 2;
    int dir = (int)floor(atan2(dy, dx) * (4.0 / 3.14159265358979323846) + 0.5);
    return (uint8_t)((dir + 8) % 8);
}

static uint64_t fnv64_integer(uint64_t h, uint64_t value, size_t bytes)
{
    for (size_t i=0; i<bytes; ++i) { h ^= (uint8_t)value; h *= UINT64_C(1099511628211); value >>= 8; }
    return h;
}

static uint64_t entity_state_key(const div_sim_entity_t *e)
{
    if (e->world_instance_id != 0u) return e->world_instance_id;
    uint64_t h = UINT64_C(14695981039346656037);
    h = fnv64_integer(h, e->kind, 4u);
    h = fnv64_integer(h, e->npc_index, 4u);
    for (size_t k = 0; k < sizeof e->name && e->name[k]; ++k) { h ^= (unsigned char)e->name[k]; h *= UINT64_C(1099511628211); }
    return (UINT64_C(1) << 62) | (h & UINT64_C(0x3FFFFFFFFFFFFFFF));
}

static bool record_instance_state(div_world_sim_t *s, uint32_t map, const div_sim_entity_t *e)
{
    if (map>=6u || e->kind==DIV_ENT_PORTAL || (e->kind==DIV_ENT_LOOT && e->world_instance_id==0u) ||
        (e->kind!=DIV_ENT_DOOR && e->alive && !e->looted)) return true;
    uint64_t key=entity_state_key(e);
    uint32_t count=s->cleared_instance_count[map], j=0;
    while (j<count && s->cleared_instances[map][j]!=key) ++j;
    if (e->kind==DIV_ENT_DOOR && !e->open) {
        if (j<count) {
            memmove(&s->cleared_instances[map][j], &s->cleared_instances[map][j+1u],
                    (count-j-1u)*sizeof s->cleared_instances[map][0]);
            s->cleared_instance_count[map]=count-1u;
        }
    } else if (j==count) {
        if (count==UINT32_MAX) return false;
        if (count==s->cleared_instance_cap[map]) {
            uint64_t cap=count ? (uint64_t)count*2u : 16u;
            if (cap>UINT32_MAX) cap=UINT32_MAX;
            if (cap>SIZE_MAX/sizeof(uint64_t)) return false;
            uint64_t *items=realloc(s->cleared_instances[map], (size_t)cap*sizeof *items);
            if (!items) return false;
            s->cleared_instances[map]=items;
            s->cleared_instance_cap[map]=(uint32_t)cap;
        }
        s->cleared_instances[map][count]=key;
        s->cleared_instance_count[map]=count+1u;
    }
    return true;
}

static void drop_entity_refs(div_world_sim_t *s, uint32_t id)
{
    if (s->target_entity_id == id) s->target_entity_id = 0u;
    uint32_t kept_cmds = 0u;
    for (uint32_t q = 0; q < s->cmd_queue_len; ++q) {
        div_sim_cmd_t cmd = s->cmd_queue[q];
        if ((cmd.cmd == DIV_CMD_ATTACK || cmd.cmd == DIV_CMD_INTERACT) && cmd.entity_id == id) continue;
        s->cmd_queue[kept_cmds++] = cmd;
    }
    s->cmd_queue_len = kept_cmds;
    s->queued_cmd = kept_cmds ? s->cmd_queue[0].cmd : DIV_CMD_NONE;
    s->queued_entity_id = kept_cmds ? s->cmd_queue[0].entity_id : 0u;
    if (kept_cmds) { s->queued_x = s->cmd_queue[0].x; s->queued_y = s->cmd_queue[0].y; }
}

size_t div_world_sim_stream_dynamic_entities(div_world_sim_t *s, div_world_scene_t *scene,
                                              double radius_px)
{
    if (!s || !scene || !isfinite(radius_px) || radius_px < 0 || radius_px > 1e7 ||
        s->entity_count > DIV_SIM_MAX_ENTITIES) return 0;
    const uint32_t stream_cap = DIV_SIM_MAX_ENTITIES - 16u;
    party_position_t active = party_position(s, dk_controlled(s));
    if (!valid_coord(*active.x) || !valid_coord(*active.y)) return 0;
    if (s->entity_count >= stream_cap - 8u) {
        uint32_t kept=0;
        for (uint32_t i=0; i<s->entity_count; ++i) {
            div_sim_entity_t *e=&s->entities[i];
            if (e->npc_index==UINT32_MAX && hypot(e->x-*active.x,e->y-*active.y)>1600.0) {
                if (record_instance_state(s,s->current_map_or_act,e)) {
                    drop_entity_refs(s, e->id);
                    continue;
                }
            }
            if (kept!=i) copy_entity_slot(s, kept, i);
            ++kept;
        }
        s->entity_count=kept;
    }
    div_world_scene_object_record_t objs[64];
    size_t count = div_world_scene_collect_dynamic_objects(scene, (int64_t)*active.x, (int64_t)*active.y,
                                                            (int64_t)radius_px, s->is_bd, objs, 64);
    if (count > 64) count = 64;
    size_t added = 0;
    for (size_t i = 0; i < count; ++i) {
        uint32_t kind; const char *name;
        switch (objs[i].obj_class) {
        case DIV_OBJ_CLASS_DOOR: kind=DIV_ENT_DOOR; name="Door"; break;
        case DIV_OBJ_CLASS_CONTAINER: kind=DIV_ENT_CHEST; name="Container"; break;
        case DIV_OBJ_CLASS_BARREL: kind=DIV_ENT_BARREL; name="Barrel"; break;
        case DIV_OBJ_CLASS_PORTAL: kind=DIV_ENT_PORTAL; name="Portal"; break;
        case DIV_OBJ_CLASS_PICKUP: kind=DIV_ENT_LOOT; name="Pickup"; break;
        default: continue;
        }
        if (!valid_coord((double)objs[i].world_x) || !valid_coord((double)objs[i].world_y)) continue;
        uint64_t inst_id = (uint64_t)objs[i].instance_id;
        if (inst_id == 0u) {
            uint64_t h = UINT64_C(14695981039346656037);
            h = fnv64_integer(h, kind, 4u);
            h = fnv64_integer(h, (uint64_t)objs[i].world_x, 8u);
            h = fnv64_integer(h, (uint64_t)objs[i].world_y, 8u);
            h = fnv64_integer(h, objs[i].sprite_id, 4u);
            inst_id = (UINT64_C(1) << 63) | (h & UINT64_C(0x3FFFFFFFFFFFFFFF));
        }
        uint32_t cur_map=s->current_map_or_act;
        bool cleared=false;
        if (cur_map < 6u)
            for (uint32_t j=0; j<s->cleared_instance_count[cur_map]; ++j)
                if (s->cleared_instances[cur_map][j]==inst_id) { cleared=true; break; }
        if (cleared && (kind==DIV_ENT_LOOT || kind==DIV_ENT_BARREL)) continue;
        bool duplicate=false;
        for (uint32_t j=0; j<s->entity_count; ++j)
            if (s->entities[j].world_instance_id==inst_id) { duplicate=true; break; }
        if (duplicate) continue;
        if (s->entity_count >= stream_cap) {
            double new_d = hypot((double)objs[i].world_x - *active.x, (double)objs[i].world_y - *active.y);
            double far_d = new_d;
            uint32_t far_idx = s->entity_count;
            for (uint32_t j = 0; j < s->entity_count; ++j) {
                div_sim_entity_t *candidate = &s->entities[j];
                if (candidate->npc_index != UINT32_MAX) continue;
                double d = hypot(candidate->x - *active.x, candidate->y - *active.y);
                if (d > far_d) { far_d = d; far_idx = j; }
            }
            if (far_idx == s->entity_count ||
                !record_instance_state(s, s->current_map_or_act, &s->entities[far_idx])) continue;
            drop_entity_refs(s, s->entities[far_idx].id);
            memmove(&s->entities[far_idx], &s->entities[far_idx + 1u],
                    (s->entity_count - far_idx - 1u) * sizeof s->entities[0]);
            --s->entity_count;
        }
        add_entity(s,kind,name,(double)objs[i].world_x,(double)objs[i].world_y,
                   objs[i].sprite_id,0,0,0,0,UINT32_MAX);
        div_sim_entity_t *e=&s->entities[s->entity_count-1];
        e->world_instance_id=inst_id;
        if (cleared) {
            if (kind==DIV_ENT_CHEST) { e->looted=true; e->open=true; }
            else if (kind==DIV_ENT_DOOR) e->open=true;
        }
        if (kind == DIV_ENT_PORTAL) {
            /* Streamed object records lack link destinations; seal until story data resolves them. */
            e->portal_target_map=UINT32_MAX;
            e->portal_tx=-1; e->portal_ty=-1;
        }
        ++added;
    }
    return added;
}

div_status_t div_world_sim_transition_map(div_world_sim_t *s, div_world_scene_t *scene,
    const char *data_dir, const char *save_dir, uint32_t target_map_or_act,
    int32_t spawn_tx, int32_t spawn_ty)
{
    if (!s || !scene || !data_dir || (s->is_bd && (target_map_or_act < 1 || target_map_or_act > 5)))
        return DIV_ERR_INVALID;
    div_world_scene_t next = {0};
    div_status_t status=div_world_scene_open_map(&next,data_dir,s->is_bd,target_map_or_act,save_dir);
    if (status != DIV_OK) { div_world_scene_close(&next); return status; }
    int64_t def_x=0, def_y=0;
    div_world_scene_find_default_spawn(&next, s->is_bd, &def_x, &def_y);
    int64_t x=def_x, y=def_y;
    if (spawn_tx >= 0 && spawn_ty >= 0) {
        x=(int64_t)spawn_tx*64+32; y=(int64_t)spawn_ty*64+32;
        if (!valid_coord((double)x) || !valid_coord((double)y) || !div_world_scene_is_walkable(&next, x, y, s->is_bd))
            { x=def_x; y=def_y; }
    }
    if (!valid_coord((double)x) || !valid_coord((double)y)) { div_world_scene_close(&next); return DIV_ERR_BOUNDS; }
    uint32_t old_map=s->current_map_or_act;
    div_world_sim_t recorded = *s;
    if (old_map < 6u) {
        uint32_t count = s->cleared_instance_count[old_map];
        recorded.cleared_instances[old_map] = NULL;
        recorded.cleared_instance_cap[old_map] = count;
        if (count) {
            recorded.cleared_instances[old_map] = malloc((size_t)count * sizeof(uint64_t));
            if (!recorded.cleared_instances[old_map]) { div_world_scene_close(&next); return DIV_ERR_INTERNAL; }
            memcpy(recorded.cleared_instances[old_map], s->cleared_instances[old_map], (size_t)count * sizeof(uint64_t));
        }
        for (uint32_t i=0; i<s->entity_count; ++i) {
            const div_sim_entity_t *e = &s->entities[i];
            if (!record_instance_state(&recorded, old_map, e)) {
                free(recorded.cleared_instances[old_map]); div_world_scene_close(&next); return DIV_ERR_INTERNAL;
            }
        }
    }
    if (s->is_bd) {
        uint32_t active=0, generation=0;
        int32_t result=div_ada_campaign_stage_act(target_map_or_act,0,target_map_or_act,0,0);
        if (result==DIV_OK) result=div_ada_campaign_validate_and_commit_act(1,1,1,&active,&generation);
        if (result!=DIV_OK) { if (old_map < 6u) free(recorded.cleared_instances[old_map]); div_world_scene_close(&next); return (div_status_t)result; }
    }
    if (old_map < 6u) {
        free(s->cleared_instances[old_map]);
        s->cleared_instances[old_map] = recorded.cleared_instances[old_map];
        s->cleared_instance_count[old_map] = recorded.cleared_instance_count[old_map];
        s->cleared_instance_cap[old_map] = recorded.cleared_instance_cap[old_map];
        s->map_pyramid_placed[old_map]=s->pyramid_placed;
        s->map_pyramid_x[old_map]=s->pyramid_x; s->map_pyramid_y[old_map]=s->pyramid_y;
        /* Preserve previously deferred bags; finite map enemies stay within DIV_SIM_MAX_SAVED_LOOT. */
        s->saved_enemy_count[old_map]=0;
        for (uint32_t i=0; i<s->entity_count; ++i) {
            div_sim_entity_t *e=&s->entities[i];
            if (e->kind==DIV_ENT_ENEMY && (!e->alive || e->hp<e->max_hp) && s->saved_enemy_count[old_map]<DIV_SIM_MAX_SAVED_ENEMIES) {
                uint32_t n=s->saved_enemy_count[old_map]++;
                s->saved_enemy_key[old_map][n]=entity_state_key(e); s->saved_enemy_hp[old_map][n]=e->alive ? e->hp : 0;
                s->saved_enemy_x[old_map][n]=(float)e->x; s->saved_enemy_y[old_map][n]=(float)e->y;
            }
            if (e->kind==DIV_ENT_LOOT && !e->looted && e->world_instance_id==0u && s->saved_loot_count[old_map]<DIV_SIM_MAX_SAVED_LOOT) {
                uint32_t n=s->saved_loot_count[old_map]++;
                s->saved_loot_x[old_map][n]=(float)e->x; s->saved_loot_y[old_map][n]=(float)e->y;
            }
        }
    }
    div_world_scene_close(scene); *scene=next;
    s->current_map_or_act=target_map_or_act;
    /* Acts 2-5 always have the Death Knight in the party. */
    if (s->is_bd && target_map_or_act >= 2u && !s->dk_joined) s->dk_joined = true;
    if (target_map_or_act < 6u) {
        s->pyramid_placed=s->map_pyramid_placed[target_map_or_act];
        s->pyramid_x=s->map_pyramid_x[target_map_or_act]; s->pyramid_y=s->map_pyramid_y[target_map_or_act];
    } else {
        s->pyramid_placed=false; s->pyramid_x=0.0; s->pyramid_y=0.0;
    }
    s->x=(double)x; s->y=(double)y;
    s->spawn_x=valid_coord((double)def_x) ? (double)def_x : (double)x;
    s->spawn_y=valid_coord((double)def_y) ? (double)def_y : (double)y;
    s->dkx=s->x-32; s->dky=s->y;
    s->path_len=s->path_idx=0; s->target_entity_id=0;
    s->cmd_queue_len=0; s->queued_cmd=DIV_CMD_NONE; s->queued_entity_id=0;
    s->map_transition_pending=false; s->pending_target_map=0; s->pending_target_tx=s->pending_target_ty=0;
    s->pending_dialog=false; s->pending_dialog_npc=0;
    /* Reset map-local entities; preserve hero, inventory, progress, and story. */
    memset(s->projs,0,sizeof s->projs); memset(s->popups,0,sizeof s->popups); memset(s->entities,0,sizeof s->entities); s->entity_count=0;
    seed_default_entities(s);
    if (target_map_or_act < 6u)
        for (uint32_t i=0; i<s->entity_count; ++i) {
            div_sim_entity_t *e=&s->entities[i];
            uint64_t key=entity_state_key(e);
            for (uint32_t j=0; j<s->cleared_instance_count[target_map_or_act]; ++j) {
                if (s->cleared_instances[target_map_or_act][j]!=key) continue;
                if (e->kind==DIV_ENT_ENEMY) { e->alive=false; e->anim_state=DIV_ANIM_DIE; e->anim_timer=0.0f; }
                else if (e->kind==DIV_ENT_CHEST) { e->looted=true; e->open=true; }
                else if (e->kind==DIV_ENT_DOOR) e->open=true;
                else if (e->kind==DIV_ENT_BARREL) e->alive=false;
                break;
            }
        }
    if (target_map_or_act < 6u) {
        for (uint32_t i=0; i<s->entity_count; ++i) {
            div_sim_entity_t *e=&s->entities[i];
            if (e->kind!=DIV_ENT_ENEMY) continue;
            uint64_t key=entity_state_key(e);
            for (uint32_t j=0; j<s->saved_enemy_count[target_map_or_act]; ++j) {
                if (s->saved_enemy_key[target_map_or_act][j]!=key) continue;
                int32_t hp=s->saved_enemy_hp[target_map_or_act][j];
                e->x=s->saved_enemy_x[target_map_or_act][j]; e->y=s->saved_enemy_y[target_map_or_act][j];
                if (e->alive && hp>0) e->hp=hp<1 ? 1 : (hp>e->max_hp ? e->max_hp : hp);
                break;
            }
        }
        uint32_t restored = 0, total = s->saved_loot_count[target_map_or_act];
        while (restored < total && s->entity_count < DIV_SIM_MAX_ENTITIES) {
            add_entity(s,DIV_ENT_LOOT,"Loot Bag",s->saved_loot_x[target_map_or_act][restored],s->saved_loot_y[target_map_or_act][restored],0,0,0,0,0,0);
            ++restored;
        }
        if (restored < total) {
            memmove(s->saved_loot_x[target_map_or_act], s->saved_loot_x[target_map_or_act] + restored, (total - restored) * sizeof(float));
            memmove(s->saved_loot_y[target_map_or_act], s->saved_loot_y[target_map_or_act] + restored, (total - restored) * sizeof(float));
        }
        s->saved_loot_count[target_map_or_act] = total - restored;
    }
    (void)div_world_sim_stream_dynamic_entities(s,scene,2048.0);
    return DIV_OK;
}

size_t div_world_sim_stream_retail_population(div_world_sim_t *s,
                                              const div_retail_world_pop_t *pop,
                                              double radius_px)
{
    if (!s || !pop || !pop->agents || pop->agent_count == 0u ||
        !isfinite(radius_px) || radius_px <= 0.0 || s->entity_count >= DIV_SIM_MAX_ENTITIES)
        return 0u;
    party_position_t active = party_position(s, dk_controlled(s));
    if (!valid_coord(*active.x) || !valid_coord(*active.y)) return 0u;
    const uint32_t reserve_cap = DIV_SIM_MAX_ENTITIES - 8u;
    size_t added = 0u;
    for (uint32_t i = 0u; i < pop->agent_count && s->entity_count < reserve_cap; ++i) {
        const div_retail_agent_t *ag = &pop->agents[i];
        if (ag->is_hero || ag->is_dk) continue;
        const char *name = ag->display_name[0] ? ag->display_name : ag->unique_name;
        if (!name[0] || strstr(name, "Dummy") != NULL) continue;
        double dx = (double)ag->world_x - *active.x;
        double dy = (double)ag->world_y - *active.y;
        if (fabs(dx) > radius_px || fabs(dy) > radius_px || hypot(dx, dy) > radius_px) continue;
        uint64_t inst_id = (UINT64_C(0x52455400) << 32) | (uint64_t)i;
        bool dup = false;
        for (uint32_t j = 0u; j < s->entity_count; ++j) {
            if (s->entities[j].world_instance_id == inst_id) { dup = true; break; }
            if (hypot(s->entities[j].x - (double)ag->world_x,
                      s->entities[j].y - (double)ag->world_y) < 16.0 &&
                strcmp(s->entities[j].name, name) == 0) { dup = true; break; }
        }
        if (dup) continue;
        uint32_t cur_map = s->current_map_or_act;
        bool cleared = false;
        if (cur_map < 6u) {
            for (uint32_t j = 0u; j < s->cleared_instance_count[cur_map]; ++j) {
                if (s->cleared_instances[cur_map][j] == inst_id) { cleared = true; break; }
            }
        }
        if (cleared) continue;
        uint32_t kind = ag->is_hostile ? DIV_ENT_ENEMY : DIV_ENT_NPC;
        int32_t hp = (int32_t)(ag->max_hp > 0u && ag->max_hp <= 100000u ? ag->max_hp : 55u);
        int32_t atk = ag->is_hostile ? (6 + (int32_t)(ag->level < 30u ? ag->level : 30u)) : 0;
        int32_t xp = ag->is_hostile ? (45 + (int32_t)(ag->level < 30u ? ag->level * 5u : 150u)) : 0;
        int32_t gold = ag->is_hostile ? (12 + (int32_t)(ag->level < 20u ? ag->level * 3u : 60u)) : 0;
        uint32_t sprite = s->is_bd ? 0u : div_dd1_sprite_for_agent(name, ag->is_hostile, ag->is_merchant);
        add_entity(s, kind, name, (double)ag->world_x, (double)ag->world_y,
                   sprite, hp, atk, xp, gold, i);
        div_sim_entity_t *e = &s->entities[s->entity_count - 1u];
        e->world_instance_id = inst_id;
        e->is_merchant = ag->is_merchant;
        if (s->is_bd && ag->creature_hint[0]) {
            snprintf(e->creature_dir, sizeof e->creature_dir, "%s", ag->creature_hint);
        }
        ++added;
    }
    return added;
}

div_status_t div_world_sim_load_file(div_world_sim_t *s, div_story_runtime_t *story, const char *path)
{ return div_world_sim_load_file_ex(s, story, path, true, NULL); }
