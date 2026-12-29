with Interfaces.C;
with System;

package Divinity.FFI with Preelaborate is
   type Input_Frame is record
      Move_X : I16;
      Move_Y : I16;
      Buttons : U32;
      Target_X : I32;
      Target_Y : I32;
      Target_Id : U32;
      Action_Kind : U8;
      Active : U8;
      Reserved : U16;
   end record with Convention => C, Alignment => 4;
   for Input_Frame'Size use 192;
   for Input_Frame use record
      Move_X at 0 range 0 .. 15;
      Move_Y at 2 range 0 .. 15;
      Buttons at 4 range 0 .. 31;
      Target_X at 8 range 0 .. 31;
      Target_Y at 12 range 0 .. 31;
      Target_Id at 16 range 0 .. 31;
      Action_Kind at 20 range 0 .. 7;
      Active at 21 range 0 .. 7;
      Reserved at 22 range 0 .. 15;
   end record;
   pragma Compile_Time_Error (Input_Frame'Size /= 192, "Input_Frame size");

   type Input_Players is array (Player_Index) of Input_Frame
     with Convention => C, Component_Size => 192;

   type Tick_Input_Batch is record
      Tick : U64;
      Active_Mask : U32;
      Reserved : U32;
      Players : Input_Players;
   end record with Convention => C, Alignment => 8;
   for Tick_Input_Batch'Size use 896;
   for Tick_Input_Batch use record
      Tick at 0 range 0 .. 63;
      Active_Mask at 8 range 0 .. 31;
      Reserved at 12 range 0 .. 31;
      Players at 16 range 0 .. 767;
   end record;
   pragma Compile_Time_Error (Tick_Input_Batch'Size /= 896, "Tick_Input_Batch size");

   type Player_Snapshot is record
      Entity_Id : U32;
      Pos_X_Q16 : I32;
      Pos_Y_Q16 : I32;
      Hp : I32;
      Max_Hp : I32;
      Mana : U16;
      Max_Mana : U16;
      Status_Flags : U8;
      Active : U8;
      Cc_Ticks : U8;
      Level : U8;
      Reserved : U32;
   end record with Convention => C, Alignment => 4;
   for Player_Snapshot'Size use 256;
   for Player_Snapshot use record
      Entity_Id at 0 range 0 .. 31;
      Pos_X_Q16 at 4 range 0 .. 31;
      Pos_Y_Q16 at 8 range 0 .. 31;
      Hp at 12 range 0 .. 31;
      Max_Hp at 16 range 0 .. 31;
      Mana at 20 range 0 .. 15;
      Max_Mana at 22 range 0 .. 15;
      Status_Flags at 24 range 0 .. 7;
      Active at 25 range 0 .. 7;
      Cc_Ticks at 26 range 0 .. 7;
      Level at 27 range 0 .. 7;
      Reserved at 28 range 0 .. 31;
   end record;
   pragma Compile_Time_Error (Player_Snapshot'Size /= 256, "Player_Snapshot size");

   type Snapshot_Players is array (Player_Index) of Player_Snapshot
     with Convention => C, Component_Size => 256;

   type Render_Snapshot is record
      Tick : U64;
      Campaign_Id : U32;
      Rules_Flags : U32;
      Entity_Count : U32;
      Door_Open_Mask : U32;
      Light_Version : U32;
      Reserved : U32;
      Players : Snapshot_Players;
   end record with Convention => C, Alignment => 8;
   for Render_Snapshot'Size use 1280;
   for Render_Snapshot use record
      Tick at 0 range 0 .. 63;
      Campaign_Id at 8 range 0 .. 31;
      Rules_Flags at 12 range 0 .. 31;
      Entity_Count at 16 range 0 .. 31;
      Door_Open_Mask at 20 range 0 .. 31;
      Light_Version at 24 range 0 .. 31;
      Reserved at 28 range 0 .. 31;
      Players at 32 range 0 .. 1023;
   end record;
   pragma Compile_Time_Error (Render_Snapshot'Size /= 1280, "Render_Snapshot size");

   type Audio_Event is record
      Event_Kind : U16;
      Cue_Id : U16;
      World_X : I32;
      World_Y : I32;
      Gain_Q12 : U16;
      Flags : U16;
   end record with Convention => C, Alignment => 4;
   for Audio_Event'Size use 128;
   for Audio_Event use record
      Event_Kind at 0 range 0 .. 15;
      Cue_Id at 2 range 0 .. 15;
      World_X at 4 range 0 .. 31;
      World_Y at 8 range 0 .. 31;
      Gain_Q12 at 12 range 0 .. 15;
      Flags at 14 range 0 .. 15;
   end record;
   pragma Compile_Time_Error (Audio_Event'Size /= 128, "Audio_Event size");

   type Audio_Events is array (0 .. Max_Audio_Events - 1) of Audio_Event
     with Convention => C, Component_Size => 128;

   type Audio_Event_Batch is record
      Tick : U64;
      Count : U32;
      Eax_Preset : U32;
      Events : Audio_Events;
   end record with Convention => C, Alignment => 8;
   for Audio_Event_Batch'Size use 1152;
   for Audio_Event_Batch use record
      Tick at 0 range 0 .. 63;
      Count at 8 range 0 .. 31;
      Eax_Preset at 12 range 0 .. 31;
      Events at 16 range 0 .. 1023;
   end record;
   pragma Compile_Time_Error (Audio_Event_Batch'Size /= 1152, "Audio_Event_Batch size");

   type Osiris_IR_Header is record
      Magic : U32;
      Version : U32;
      Fact_Count : U32;
      Rule_Count : U32;
      Goal_Count : U32;
      String_Count : U32;
      Event_Count : U32;
      Reserved : U32;
   end record with Convention => C, Alignment => 4;
   for Osiris_IR_Header'Size use 256;
   for Osiris_IR_Header use record
      Magic at 0 range 0 .. 31;
      Version at 4 range 0 .. 31;
      Fact_Count at 8 range 0 .. 31;
      Rule_Count at 12 range 0 .. 31;
      Goal_Count at 16 range 0 .. 31;
      String_Count at 20 range 0 .. 31;
      Event_Count at 24 range 0 .. 31;
      Reserved at 28 range 0 .. 31;
   end record;
   pragma Compile_Time_Error (Osiris_IR_Header'Size /= 256, "Osiris_IR_Header size");

   type Item_Ids is array (0 .. 2) of U32
     with Convention => C, Component_Size => 32;
   subtype Hero_Name is Byte_Array (0 .. 15);
   subtype SHA256_Digest is Divinity.SHA256_Digest;

   type Legacy_Record is record
      Magic : U32;
      Schema_Version : U32;
      Mode : U32;
      Source_Build : U32;
      Import_Id : U64;
      Hero_Archetype : U32;
      Gold_Share : U32;
      Item_Ids : FFI.Item_Ids;
      Skill_Mask : U32;
      Hero_Name : FFI.Hero_Name;
      Digest : SHA256_Digest;
   end record with Convention => C, Alignment => 8;
   for Legacy_Record'Size use 768;
   for Legacy_Record use record
      Magic at 0 range 0 .. 31;
      Schema_Version at 4 range 0 .. 31;
      Mode at 8 range 0 .. 31;
      Source_Build at 12 range 0 .. 31;
      Import_Id at 16 range 0 .. 63;
      Hero_Archetype at 24 range 0 .. 31;
      Gold_Share at 28 range 0 .. 31;
      Item_Ids at 32 range 0 .. 95;
      Skill_Mask at 44 range 0 .. 31;
      Hero_Name at 48 range 0 .. 127;
      Digest at 64 range 0 .. 255;
   end record;
   pragma Compile_Time_Error (Legacy_Record'Size /= 768, "Legacy_Record size");

   type Coop_State is record
      Connected_Mask : U32;
      Soul_Forge_Active : U32;
      Active_Act : U32;
      Paused : U32;
      Shared_Hp : U32;
      Shared_Max_Hp : U32;
      Vote_Mask : U32;
      Reserved : U32;
   end record with Convention => C, Alignment => 4;
   for Coop_State'Size use 256;
   for Coop_State use record
      Connected_Mask at 0 range 0 .. 31;
      Soul_Forge_Active at 4 range 0 .. 31;
      Active_Act at 8 range 0 .. 31;
      Paused at 12 range 0 .. 31;
      Shared_Hp at 16 range 0 .. 31;
      Shared_Max_Hp at 20 range 0 .. 31;
      Vote_Mask at 24 range 0 .. 31;
      Reserved at 28 range 0 .. 31;
   end record;
   pragma Compile_Time_Error (Coop_State'Size /= 256, "Coop_State size");

   function Get_ABI_Version return U32
     with Export, Convention => C, External_Name => "div_ada_abi_version";
   function Init (Campaign_Id, Rules_Flags : U32; Seed : U64) return I32
     with Export, Convention => C, External_Name => "div_ada_init";
   function Reset (Seed : U64) return I32
     with Export, Convention => C, External_Name => "div_ada_reset";
   function Step_Tick
     (Inputs, Out_Render, Out_Audio : System.Address) return I32
     with Export, Convention => C, External_Name => "div_ada_step_tick";
   function State_SHA256 (Out_Hash : System.Address) return I32
     with Export, Convention => C, External_Name => "div_ada_state_sha256";
   function Serialize_Snapshot
     (Out_Buf : System.Address; Capacity : Interfaces.C.size_t;
      Out_Len : System.Address) return I32
     with Export, Convention => C, External_Name => "div_ada_serialize_snapshot";
   function Restore_Snapshot
     (Buf : System.Address; Len : Interfaces.C.size_t) return I32
     with Export, Convention => C, External_Name => "div_ada_restore_snapshot";
   function Validate_Snapshot
     (Buf : System.Address; Len : Interfaces.C.size_t) return I32
     with Export, Convention => C, External_Name => "div_ada_validate_snapshot";

   procedure Osiris_Reset
     with Export, Convention => C, External_Name => "div_ada_osiris_reset";
   function Osiris_Assert_Fact (Id, Arg0, Arg1 : U32) return I32
     with Export, Convention => C, External_Name => "div_ada_osiris_assert_fact";
   function Osiris_Retract_Fact (Id : U32) return I32
     with Export, Convention => C, External_Name => "div_ada_osiris_retract_fact";
   function Osiris_Has_Fact (Id : U32; Out_Present : System.Address) return I32
     with Export, Convention => C, External_Name => "div_ada_osiris_has_fact";
   function Osiris_Register_Goal (Id, Parent_Id : U32) return I32
     with Export, Convention => C, External_Name => "div_ada_osiris_register_goal";
   function Osiris_Register_Rule
     (Id, Cond_Fact_Id, Action_Kind, Target_Id, Arg0, Arg1 : U32) return I32
     with Export, Convention => C, External_Name => "div_ada_osiris_register_rule";
   function Osiris_Step
     (Work_Budget : U32; Out_Executed, Out_Budget_Hit : System.Address) return I32
     with Export, Convention => C, External_Name => "div_ada_osiris_step";
   function Osiris_Goal_State (Id : U32; Out_State : System.Address) return I32
     with Export, Convention => C, External_Name => "div_ada_osiris_goal_state";
   function Osiris_Digest (Out_Hash : System.Address) return I32
     with Export, Convention => C, External_Name => "div_ada_osiris_digest";

   procedure Quest_Reset
     with Export, Convention => C, External_Name => "div_ada_quest_reset";
   function Quest_Set_Flag (Flag_Id, Value : U32) return I32
     with Export, Convention => C, External_Name => "div_ada_quest_set_flag";
   function Quest_Get_Flag (Flag_Id : U32; Out_Value : System.Address) return I32
     with Export, Convention => C, External_Name => "div_ada_quest_get_flag";
   function Quest_Open (Quest_Id : U32) return I32
     with Export, Convention => C, External_Name => "div_ada_quest_open";
   function Quest_Advance (Quest_Id, Stage : U32) return I32
     with Export, Convention => C, External_Name => "div_ada_quest_advance";
   function Quest_Complete (Quest_Id : U32) return I32
     with Export, Convention => C, External_Name => "div_ada_quest_complete";
   function Quest_Digest (Out_Hash : System.Address) return I32
     with Export, Convention => C, External_Name => "div_ada_quest_digest";

   procedure Rules_Reset (Modern_Balance : U32)
     with Export, Convention => C, External_Name => "div_ada_rules_reset";
   function Rules_Spawn_Actor (Id, Archetype, Team : U32; X_Q16, Y_Q16 : I32)
      return I32
     with Export, Convention => C, External_Name => "div_ada_rules_spawn_actor";
   function Rules_Apply_CC (Target_Id, CC_Ticks : U32; Out_Applied_Ticks : System.Address)
      return I32
     with Export, Convention => C, External_Name => "div_ada_rules_apply_cc";
   --  Advances the global rules simulation by one tick and reads Target_Id's CC.
   function Rules_Tick_CC (Target_Id : U32; Out_Remaining_Ticks : System.Address)
      return I32
     with Export, Convention => C, External_Name => "div_ada_rules_tick_cc";
   function Rules_Spawn_Object (Id, Kind : U32; Tile_X, Tile_Y : I32) return I32
     with Export, Convention => C, External_Name => "div_ada_rules_spawn_object";
   function Rules_Put_In_Container (Actor_Id, Item_Id, Container_Id : U32) return I32
     with Export, Convention => C, External_Name => "div_ada_rules_put_in_container";
   function Rules_Throw_Object
     (Actor_Id, Obj_Id : U32; Dest_X_Q16, Dest_Y_Q16 : I32; High_Arc : U32)
      return I32
     with Export, Convention => C, External_Name => "div_ada_rules_throw_object";
   function Rules_Warp_To_Pyramid
     (Actor_Id, Pyramid_Id : U32; Out_X_Q16, Out_Y_Q16 : System.Address) return I32
     with Export, Convention => C, External_Name => "div_ada_rules_warp_to_pyramid";
   function Rules_Destroy_Container (Container_Id : U32) return I32
     with Export, Convention => C, External_Name => "div_ada_rules_destroy_container";
   function Rules_Digest (Out_Hash : System.Address) return I32
     with Export, Convention => C, External_Name => "div_ada_rules_digest";
   procedure Rules_Set_Nightmare (Enabled : U32)
     with Export, Convention => C, External_Name => "div_ada_rules_set_nightmare";
   function Rules_Get_Nightmare_Scale
     (Out_Enemy_Mult, Out_HP_Pct, Out_Dmg_Pct : System.Address) return I32
     with Export, Convention => C, External_Name => "div_ada_rules_get_nightmare_scale";
   function Rules_Get_Modern_Tuning
     (Out_Divine_Unlocked, Out_Summon_Pct, Out_Shield_Pct : System.Address) return I32
     with Export, Convention => C, External_Name => "div_ada_rules_get_modern_tuning";

   procedure Coop_Reset
     with Export, Convention => C, External_Name => "div_ada_coop_reset";
   function Coop_Join_P2 return I32
     with Export, Convention => C, External_Name => "div_ada_coop_join_p2";
   function Coop_Leave_P2 return I32
     with Export, Convention => C, External_Name => "div_ada_coop_leave_p2";
   function Coop_Warp_P2_To_P1 return I32
     with Export, Convention => C, External_Name => "div_ada_coop_warp_p2_to_p1";
   function Coop_Digest (Out_Hash : System.Address) return I32
     with Export, Convention => C, External_Name => "div_ada_coop_digest";

   procedure Replay_Reset
     with Export, Convention => C, External_Name => "div_ada_replay_reset";
   function Replay_Commit_Autosave (Tick : U64; Hash, Out_Slot : System.Address)
      return I32
     with Export, Convention => C, External_Name => "div_ada_replay_commit_autosave";
   function Replay_Record_Checkpoint (Tick : U64; Hash : System.Address) return I32
     with Export, Convention => C, External_Name => "div_ada_replay_record_checkpoint";
   function Replay_Compare_Peer
     (Tick : U64; Peer_Hash, Out_Paused, Out_First_Div_Tick : System.Address) return I32
     with Export, Convention => C, External_Name => "div_ada_replay_compare_peer";
   function Replay_Digest (Out_Hash : System.Address) return I32
     with Export, Convention => C, External_Name => "div_ada_replay_digest";

   procedure Campaign_Reset (Campaign_Id : U32)
     with Export, Convention => C, External_Name => "div_ada_campaign_reset";
   function Campaign_Reset_To_Act (Campaign_Id, Target_Act : U32) return I32
     with Export, Convention => C,
       External_Name => "div_ada_campaign_reset_to_act";
   function Campaign_Stage_Act
     (Target_Act, Story_Mask, Spawn_Zone : U32; X_Q16, Y_Q16 : I32) return I32
     with Export, Convention => C, External_Name => "div_ada_campaign_stage_act";
   function Campaign_Validate_And_Commit_Act
     (Assets_Ok, Story_Ok, Spawn_Ok : U32;
      Out_Active_Act, Out_Generation : System.Address) return I32
     with Export, Convention => C,
       External_Name => "div_ada_campaign_validate_and_commit_act";
   function Campaign_Soulforge_Damage
     (Target_Slot, Amount : U32; Out_Lethal_Both, Out_Shared_Hp : System.Address)
      return I32
     with Export, Convention => C, External_Name => "div_ada_campaign_soulforge_damage";
   function Campaign_Soulforge_Sync (HP, Max_HP : U32) return I32
     with Export, Convention => C, External_Name => "div_ada_campaign_soulforge_sync";
   function Campaign_Digest (Out_Hash : System.Address) return I32
     with Export, Convention => C, External_Name => "div_ada_campaign_digest";

   procedure Legacy_Reset
     with Export, Convention => C, External_Name => "div_ada_legacy_reset";
   function Legacy_Deserialize_And_Redeem
     (Buf : System.Address; Len : Interfaces.C.size_t;
      Out_Migrated, Out_Awarded_Gold, Out_Substituted_Count,
      Out_Enemy_Upscale_Pct : System.Address) return I32
     with Export, Convention => C,
       External_Name => "div_ada_legacy_deserialize_and_redeem";
   function Legacy_Has_Receipt (Import_Id : U64; Out_Present : System.Address) return I32
     with Export, Convention => C, External_Name => "div_ada_legacy_has_receipt";
   function Legacy_Digest (Out_Hash : System.Address) return I32
     with Export, Convention => C, External_Name => "div_ada_legacy_digest";

   procedure Rifts_Reset (Seed : U64)
     with Export, Convention => C, External_Name => "div_ada_rifts_reset";
   function Rifts_Generate_Floor
     (Seed : U64; Floor : U32; Out_Room_Count, Out_Wave_Count : System.Address)
      return I32
     with Export, Convention => C, External_Name => "div_ada_rifts_generate_floor";
   function Rifts_Digest (Out_Hash : System.Address) return I32
     with Export, Convention => C, External_Name => "div_ada_rifts_digest";

   procedure Randomizer_Reset
     with Export, Convention => C, External_Name => "div_ada_randomizer_reset";
   function Randomizer_Commit_Default (Seed : U64; Out_Reachable : System.Address)
      return I32
     with Export, Convention => C, External_Name => "div_ada_randomizer_commit_default";
   function Randomizer_Digest (Out_Hash : System.Address) return I32
     with Export, Convention => C, External_Name => "div_ada_randomizer_digest";

   procedure QoL_Reset
     with Export, Convention => C, External_Name => "div_ada_qol_reset";
   function QoL_Add_Map_Note (Note_Id, Map_Id, Tile_X, Tile_Y, Icon_Id : U32) return I32
     with Export, Convention => C, External_Name => "div_ada_qol_add_map_note";
   function QoL_Map_Note_Count (Out_Count : System.Address) return I32
     with Export, Convention => C, External_Name => "div_ada_qol_map_note_count";
   function QoL_Digest (Out_Hash : System.Address) return I32
     with Export, Convention => C, External_Name => "div_ada_qol_digest";
   procedure QoL_Set_Controls (Esc_Closes, Loot_All, Pan_Speed_Pct : U32)
     with Export, Convention => C, External_Name => "div_ada_qol_set_controls";
   function QoL_Loot_All
     (Hero_Slot, Item_Count : U32;
      Out_Looted, Out_Remaining : System.Address) return I32
     with Export, Convention => C, External_Name => "div_ada_qol_loot_all";
end Divinity.FFI;
