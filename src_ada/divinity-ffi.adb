with Divinity.Campaign;
with Divinity.Legacy;
with Divinity.Rifts;
with Divinity.Randomizer;
with Divinity.QoL;
with Divinity.Rules;
with Divinity.Coop;
with Divinity.Replay;
with Divinity.Core;
with Divinity.Osiris;
with Divinity.Quest;
with System.Storage_Elements;

package body Divinity.FFI is
   use type Interfaces.C.size_t;
   use type I32;
   use type U32;
   use type System.Address;
   use System.Storage_Elements;

   Snapshot_Length : constant Interfaces.C.size_t :=
     Interfaces.C.size_t (Core.Snapshot_Size);

   function Get_ABI_Version return U32 is
   begin
      return ABI_Version;
   exception
      when others => return U32 (Div_Err_Internal);
   end Get_ABI_Version;

   function Init (Campaign_Id, Rules_Flags : U32; Seed : U64) return I32 is
      Status : I32;
   begin
      Core.Init (Campaign_Id, Rules_Flags, Seed, Status);
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Init;

   function Reset (Seed : U64) return I32 is
      Status : I32;
   begin
      Core.Reset (Seed, Status);
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Reset;

   function Step_Tick
     (Inputs, Out_Render, Out_Audio : System.Address) return I32
   is
      Render : Render_Snapshot;
      Audio : Audio_Event_Batch;
      Status : I32;
   begin
      if Inputs = System.Null_Address
        or else Out_Render = System.Null_Address
        or else Out_Audio = System.Null_Address
        or else To_Integer (Inputs) mod Tick_Input_Batch'Alignment /= 0
        or else To_Integer (Out_Render) mod Render_Snapshot'Alignment /= 0
        or else To_Integer (Out_Audio) mod Audio_Event_Batch'Alignment /= 0
      then
         return Div_Err_Invalid;
      end if;

      declare
         Input_Data : Tick_Input_Batch with Import, Address => Inputs;
      begin
         Core.Step_Tick (Input_Data, Render, Audio, Status);
      end;

      if Status = Div_Ok then
         declare
            Render_Data : Render_Snapshot with Import, Address => Out_Render;
            Audio_Data : Audio_Event_Batch with Import, Address => Out_Audio;
         begin
            Render_Data := Render;
            Audio_Data := Audio;
         end;
      end if;
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Step_Tick;

   function State_SHA256 (Out_Hash : System.Address) return I32 is
      Digest : SHA256_Digest;
      Status : I32;
   begin
      if Out_Hash = System.Null_Address then
         return Div_Err_Invalid;
      end if;

      Core.State_SHA256 (Digest, Status);
      if Status = Div_Ok then
         declare
            Hash_Data : SHA256_Digest with Import, Address => Out_Hash;
         begin
            Hash_Data := Digest;
         end;
      end if;
      return Status;
   exception
      when others => return Div_Err_Internal;
   end State_SHA256;

   function Serialize_Snapshot
     (Out_Buf : System.Address; Capacity : Interfaces.C.size_t;
      Out_Len : System.Address) return I32
   is
      Buffer : Core.Snapshot_Buffer;
      Status : I32;
   begin
      if Out_Len = System.Null_Address
        or else To_Integer (Out_Len) mod Interfaces.C.size_t'Alignment /= 0
      then
         return Div_Err_Invalid;
      end if;

      declare
         Length : Interfaces.C.size_t with Import, Address => Out_Len;
      begin
         if Out_Buf = System.Null_Address then
            Length := Snapshot_Length;
            return Div_Err_Invalid;
         elsif Capacity < Snapshot_Length then
            Length := Snapshot_Length;
            return Div_Err_Bounds;
         end if;

         Core.Serialize (Buffer, Status);
         if Status = Div_Ok then
            declare
               Output : Core.Snapshot_Buffer with Import, Address => Out_Buf;
            begin
               Output := Buffer;
            end;
            Length := Snapshot_Length;
         end if;
      end;
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Serialize_Snapshot;

   function Restore_Snapshot
     (Buf : System.Address; Len : Interfaces.C.size_t) return I32
   is
      Buffer : Core.Snapshot_Buffer;
      Status : I32;
   begin
      if Buf = System.Null_Address then
         return Div_Err_Invalid;
      elsif Len /= Snapshot_Length then
         return Div_Err_Bounds;
      end if;

      declare
         Input : Core.Snapshot_Buffer with Import, Address => Buf;
      begin
         Buffer := Input;
      end;
      Core.Restore (Buffer, Status);
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Restore_Snapshot;

   function Validate_Snapshot
     (Buf : System.Address; Len : Interfaces.C.size_t) return I32
   is
      Buffer : Core.Snapshot_Buffer;
      Status : I32;
   begin
      if Buf = System.Null_Address then
         return Div_Err_Invalid;
      elsif Len /= Snapshot_Length then
         return Div_Err_Bounds;
      end if;

      declare
         Input : Core.Snapshot_Buffer with Import, Address => Buf;
      begin
         Buffer := Input;
      end;
      Core.Validate (Buffer, Status);
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Validate_Snapshot;

   function Valid_U32_Output (Output : System.Address) return Boolean is
     (Output /= System.Null_Address
      and then To_Integer (Output) mod U32'Alignment = 0);

   function Valid_U64_Output (Output : System.Address) return Boolean is
     (Output /= System.Null_Address
      and then To_Integer (Output) mod U64'Alignment = 0);

   procedure Osiris_Reset is
   begin
      Osiris.Reset;
   exception
      when others => null;
   end Osiris_Reset;

   function Osiris_Assert_Fact (Id, Arg0, Arg1 : U32) return I32 is
      Status : I32;
   begin
      Osiris.Assert_Fact (Id, Arg0, Arg1, Status);
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Osiris_Assert_Fact;

   function Osiris_Retract_Fact (Id : U32) return I32 is
      Status : I32;
   begin
      Osiris.Retract_Fact (Id, Status);
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Osiris_Retract_Fact;

   function Osiris_Has_Fact (Id : U32; Out_Present : System.Address) return I32 is
   begin
      if not Valid_U32_Output (Out_Present) then
         return Div_Err_Invalid;
      end if;

      declare
         Present : U32 with Import, Address => Out_Present;
      begin
         Present := Boolean'Pos (Osiris.Has_Fact (Id));
      end;
      return Div_Ok;
   exception
      when others => return Div_Err_Internal;
   end Osiris_Has_Fact;

   function Osiris_Register_Goal (Id, Parent_Id : U32) return I32 is
      Status : I32;
   begin
      Osiris.Register_Goal (Id, Parent_Id, Osiris.Active, Status);
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Osiris_Register_Goal;

   function Osiris_Register_Rule
     (Id, Cond_Fact_Id, Action_Kind, Target_Id, Arg0, Arg1 : U32) return I32
   is
      Status : I32;
   begin
      if Action_Kind > Osiris.Action_Kind'Pos (Osiris.Action_Kind'Last) then
         return Div_Err_Invalid;
      end if;

      Osiris.Register_Rule
        (Id, Cond_Fact_Id, Osiris.Action_Kind'Val (Action_Kind),
         Target_Id, Arg0, Arg1, Status);
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Osiris_Register_Rule;

   function Osiris_Step
     (Work_Budget : U32; Out_Executed, Out_Budget_Hit : System.Address) return I32
   is
      Executed : Natural;
      Budget_Hit : Boolean;
   begin
      if not Valid_U32_Output (Out_Executed)
        or else not Valid_U32_Output (Out_Budget_Hit)
        or else Work_Budget = 0
      then
         return Div_Err_Invalid;
      elsif Work_Budget > U32 (Positive'Last) then
         return Div_Err_Bounds;
      end if;

      Osiris.Step_Rules (Positive (Work_Budget), Executed, Budget_Hit);
      declare
         Executed_Data : U32 with Import, Address => Out_Executed;
         Budget_Data : U32 with Import, Address => Out_Budget_Hit;
      begin
         Executed_Data := U32 (Executed);
         Budget_Data := Boolean'Pos (Budget_Hit);
      end;
      return Div_Ok;
   exception
      when others => return Div_Err_Internal;
   end Osiris_Step;

   function Osiris_Goal_State (Id : U32; Out_State : System.Address) return I32 is
   begin
      if not Valid_U32_Output (Out_State) then
         return Div_Err_Invalid;
      end if;

      declare
         State : U32 with Import, Address => Out_State;
      begin
         State := Osiris.Goal_State_Kind'Pos (Osiris.Goal_State (Id));
      end;
      return Div_Ok;
   exception
      when others => return Div_Err_Internal;
   end Osiris_Goal_State;

   function Osiris_Digest (Out_Hash : System.Address) return I32 is
      Digest : SHA256_Digest;
   begin
      if Out_Hash = System.Null_Address then
         return Div_Err_Invalid;
      end if;

      Osiris.Compute_Digest (Digest);
      declare
         Hash_Data : SHA256_Digest with Import, Address => Out_Hash;
      begin
         Hash_Data := Digest;
      end;
      return Div_Ok;
   exception
      when others => return Div_Err_Internal;
   end Osiris_Digest;

   procedure Quest_Reset is
   begin
      Quest.Reset;
   exception
      when others => null;
   end Quest_Reset;

   function Quest_Set_Flag (Flag_Id, Value : U32) return I32 is
      Status : I32;
   begin
      Quest.Set_Flag (Flag_Id, Value /= 0, Status);
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Quest_Set_Flag;

   function Quest_Get_Flag (Flag_Id : U32; Out_Value : System.Address) return I32 is
   begin
      if not Valid_U32_Output (Out_Value) then
         return Div_Err_Invalid;
      end if;

      declare
         Value : U32 with Import, Address => Out_Value;
      begin
         Value := Boolean'Pos (Quest.Get_Flag (Flag_Id));
      end;
      return Div_Ok;
   exception
      when others => return Div_Err_Internal;
   end Quest_Get_Flag;

   function Quest_Open (Quest_Id : U32) return I32 is
      Status : I32;
   begin
      Quest.Open_Quest (Quest_Id, 0, Quest.Role_None, Status);
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Quest_Open;

   function Quest_Advance (Quest_Id, Stage : U32) return I32 is
      Status : I32;
   begin
      if Stage > U32 (Quest.Stage_Number'Last) then
         return Div_Err_Bounds;
      end if;

      Quest.Advance_Quest_Stage (Quest_Id, Quest.Stage_Number (Stage), Status);
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Quest_Advance;

   function Quest_Complete (Quest_Id : U32) return I32 is
      Status : I32;
   begin
      Quest.Complete_Quest (Quest_Id, Status);
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Quest_Complete;

   function Quest_Digest (Out_Hash : System.Address) return I32 is
      Digest : SHA256_Digest;
   begin
      if Out_Hash = System.Null_Address then
         return Div_Err_Invalid;
      end if;

      Quest.Compute_Digest (Digest);
      declare
         Hash_Data : SHA256_Digest with Import, Address => Out_Hash;
      begin
         Hash_Data := Digest;
      end;
      return Div_Ok;
   exception
      when others => return Div_Err_Internal;
   end Quest_Digest;

   procedure Rules_Reset (Modern_Balance : U32) is
   begin
      Rules.Reset (Mode => (if Modern_Balance /= 0 then Rules.Mode_Modern_Balance
                            else Rules.Mode_Vanilla));
   exception
      when others => null;
   end Rules_Reset;

   function Rules_Spawn_Actor (Id, Archetype, Team : U32; X_Q16, Y_Q16 : I32)
      return I32 is
      Status : I32;
   begin
      if Id not in 1 .. Rules.Max_Entities or else Archetype > 2
        or else Team > U32 (U8'Last)
        or else X_Q16 not in Rules.World_Q16 or else Y_Q16 not in Rules.World_Q16
      then
         return Div_Err_Bounds;
      end if;
      Rules.Spawn_Entity (Rules.Valid_Entity_Id (Id),
        Rules.Archetype_Kind'Val (Archetype), True, U8 (Team),
        X_Q16, Y_Q16, 1, Status);
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Rules_Spawn_Actor;

   function Rules_Apply_CC (Target_Id, CC_Ticks : U32; Out_Applied_Ticks : System.Address)
      return I32 is
      Applied, Immune : Boolean;
      Status : I32;
   begin
      if not Valid_U32_Output (Out_Applied_Ticks) then return Div_Err_Invalid; end if;
      if Target_Id not in 1 .. Rules.Max_Entities or else CC_Ticks = 0
        or else CC_Ticks > U32 (Positive'Last)
      then return Div_Err_Bounds; end if;
      Rules.Apply_CC (Rules.Valid_Entity_Id (Target_Id), Rules.Status_Stunned,
                      Positive (CC_Ticks), Applied, Immune, Status);
      if Status = Div_Ok then
         declare
            Output : U32 with Import, Address => Out_Applied_Ticks;
         begin
            Output := (if Applied then U32 (Rules.Get_Entity_CC_Ticks
                         (Rules.Valid_Entity_Id (Target_Id))) else 0);
         end;
      end if;
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Rules_Apply_CC;

   function Rules_Tick_CC (Target_Id : U32; Out_Remaining_Ticks : System.Address)
      return I32 is
   begin
      if not Valid_U32_Output (Out_Remaining_Ticks) then return Div_Err_Invalid; end if;
      if Target_Id not in 1 .. Rules.Max_Entities then return Div_Err_Bounds; end if;
      if not Rules.Is_Entity_Active (Rules.Valid_Entity_Id (Target_Id)) then
         return Div_Err_Invalid;
      end if;
      Rules.Advance_Tick;
      declare
         Output : U32 with Import, Address => Out_Remaining_Ticks;
      begin
         Output := U32 (Rules.Get_Entity_CC_Ticks (Rules.Valid_Entity_Id (Target_Id)));
      end;
      return Div_Ok;
   exception
      when others => return Div_Err_Internal;
   end Rules_Tick_CC;

   function Rules_Spawn_Object (Id, Kind : U32; Tile_X, Tile_Y : I32) return I32 is
      Status : I32;
   begin
      if Id not in 1 .. Rules.Max_Objects or else Kind not in 1 .. 6
        or else Tile_X not in 0 .. Rules.Map_Width - 1
        or else Tile_Y not in 0 .. Rules.Map_Height - 1
      then return Div_Err_Bounds; end if;
      Rules.Spawn_Object (Rules.Valid_Object_Id (Id), Rules.Object_Kind'Val (Kind), 1,
        Rules.Tile_Center_Q16 (Natural (Tile_X)), Rules.Tile_Center_Q16 (Natural (Tile_Y)),
        1, Status);
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Rules_Spawn_Object;

   function Rules_Put_In_Container (Actor_Id, Item_Id, Container_Id : U32) return I32 is
      Status : I32;
   begin
      if Actor_Id not in 1 .. Rules.Max_Entities or else Item_Id not in 1 .. Rules.Max_Objects
        or else Container_Id not in 1 .. Rules.Max_Objects
      then return Div_Err_Bounds; end if;
      Rules.Put_In_Container (Rules.Valid_Entity_Id (Actor_Id), Rules.Valid_Object_Id (Item_Id),
                              Rules.Valid_Object_Id (Container_Id), Status);
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Rules_Put_In_Container;

   function Rules_Throw_Object
     (Actor_Id, Obj_Id : U32; Dest_X_Q16, Dest_Y_Q16 : I32; High_Arc : U32)
      return I32 is
      Status : I32;
   begin
      if Actor_Id not in 1 .. Rules.Max_Entities or else Obj_Id not in 1 .. Rules.Max_Objects
        or else Dest_X_Q16 not in Rules.World_Q16 or else Dest_Y_Q16 not in Rules.World_Q16
      then return Div_Err_Bounds; end if;
      Rules.Throw_Object (Rules.Valid_Entity_Id (Actor_Id), Rules.Valid_Object_Id (Obj_Id),
                          Dest_X_Q16, Dest_Y_Q16, High_Arc /= 0, Status);
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Rules_Throw_Object;

   function Rules_Warp_To_Pyramid
     (Actor_Id, Pyramid_Id : U32; Out_X_Q16, Out_Y_Q16 : System.Address) return I32 is
      Status : I32;
      X, Y : Rules.World_Q16;
   begin
      if not Valid_U32_Output (Out_X_Q16) or else not Valid_U32_Output (Out_Y_Q16) then
         return Div_Err_Invalid;
      end if;
      if Actor_Id not in 1 .. Rules.Max_Entities or else Pyramid_Id not in 1 .. Rules.Max_Objects
      then return Div_Err_Bounds; end if;
      Rules.Warp_To_Pyramid (Rules.Valid_Entity_Id (Actor_Id),
                             Rules.Valid_Object_Id (Pyramid_Id), Status);
      if Status = Div_Ok then
         Rules.Get_Entity_Pos (Rules.Valid_Entity_Id (Actor_Id), X, Y, Status);
         if Status = Div_Ok then
            declare
               Out_X : I32 with Import, Address => Out_X_Q16;
               Out_Y : I32 with Import, Address => Out_Y_Q16;
            begin
               Out_X := X; Out_Y := Y;
            end;
         end if;
      end if;
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Rules_Warp_To_Pyramid;

   function Rules_Destroy_Container (Container_Id : U32) return I32 is
      Status : I32;
      Count : Natural;
   begin
      if Container_Id not in 1 .. Rules.Max_Objects then return Div_Err_Bounds; end if;
      Rules.Destroy_Container (Rules.Valid_Object_Id (Container_Id), Count, Status);
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Rules_Destroy_Container;

   function Rules_Digest (Out_Hash : System.Address) return I32 is
      Digest : SHA256_Digest;
   begin
      if Out_Hash = System.Null_Address then return Div_Err_Invalid; end if;
      Rules.Compute_Digest (Digest);
      declare
         Output : SHA256_Digest with Import, Address => Out_Hash;
      begin
         Output := Digest;
      end;
      return Div_Ok;
   exception
      when others => return Div_Err_Internal;
   end Rules_Digest;

   procedure Rules_Set_Nightmare (Enabled : U32) is
   begin
      Rules.Set_Nightmare_Mode (Enabled /= 0);
   exception
      when others => null;
   end Rules_Set_Nightmare;

   function Rules_Get_Nightmare_Scale
     (Out_Enemy_Mult, Out_HP_Pct, Out_Dmg_Pct : System.Address) return I32
   is
      Enemy_Mult, HP_Pct, Dmg_Pct : Positive;
   begin
      if not Valid_U32_Output (Out_Enemy_Mult)
        or else not Valid_U32_Output (Out_HP_Pct)
        or else not Valid_U32_Output (Out_Dmg_Pct)
      then
         return Div_Err_Invalid;
      end if;
      Rules.Get_Nightmare_Scaling (Enemy_Mult, HP_Pct, Dmg_Pct);
      declare
         Out_Enemy : U32 with Import, Address => Out_Enemy_Mult;
         Out_HP : U32 with Import, Address => Out_HP_Pct;
         Out_Dmg : U32 with Import, Address => Out_Dmg_Pct;
      begin
         Out_Enemy := U32 (Enemy_Mult);
         Out_HP := U32 (HP_Pct);
         Out_Dmg := U32 (Dmg_Pct);
      end;
      return Div_Ok;
   exception
      when others => return Div_Err_Internal;
   end Rules_Get_Nightmare_Scale;

   function Rules_Get_Modern_Tuning
     (Out_Divine_Unlocked, Out_Summon_Pct, Out_Shield_Pct : System.Address) return I32
   is
      Divine_Unlocked : Boolean;
      Summon_Pct, Shield_Pct : Positive;
   begin
      if not Valid_U32_Output (Out_Divine_Unlocked)
        or else not Valid_U32_Output (Out_Summon_Pct)
        or else not Valid_U32_Output (Out_Shield_Pct)
      then
         return Div_Err_Invalid;
      end if;
      Rules.Get_Modern_Tuning (Divine_Unlocked, Summon_Pct, Shield_Pct);
      declare
         Out_Divine : U32 with Import, Address => Out_Divine_Unlocked;
         Out_Summon : U32 with Import, Address => Out_Summon_Pct;
         Out_Shield : U32 with Import, Address => Out_Shield_Pct;
      begin
         Out_Divine := U32 (Boolean'Pos (Divine_Unlocked));
         Out_Summon := U32 (Summon_Pct);
         Out_Shield := U32 (Shield_Pct);
      end;
      return Div_Ok;
   exception
      when others => return Div_Err_Internal;
   end Rules_Get_Modern_Tuning;

   procedure Coop_Reset is
   begin
      Coop.Reset;
   exception
      when others => null;
   end Coop_Reset;

   function Coop_Join_P2 return I32 is
      Zone : U32;
      X, Y : Q16_16;
      Status : I32;
   begin
      Coop.Get_Player_Position (Coop.P1, Zone, X, Y);
      Coop.Drop_In_P2 (X, Y, Zone, Status);
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Coop_Join_P2;

   function Coop_Leave_P2 return I32 is
      Status : I32;
   begin
      Coop.Drop_Out_P2 (Status);
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Coop_Leave_P2;

   function Coop_Warp_P2_To_P1 return I32 is
      Status : I32;
   begin
      Coop.Warp_P2_To_P1 (Status);
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Coop_Warp_P2_To_P1;

   function Coop_Digest (Out_Hash : System.Address) return I32 is
      Digest : SHA256_Digest;
   begin
      if Out_Hash = System.Null_Address then return Div_Err_Invalid; end if;
      Coop.Compute_Digest (Digest);
      declare
         Output : SHA256_Digest with Import, Address => Out_Hash;
      begin
         Output := Digest;
      end;
      return Div_Ok;
   exception
      when others => return Div_Err_Internal;
   end Coop_Digest;

   procedure Replay_Reset is
   begin
      Replay.Reset;
   exception
      when others => null;
   end Replay_Reset;

   function Replay_Commit_Autosave (Tick : U64; Hash, Out_Slot : System.Address)
      return I32 is
      Status : I32;
      Slot : Replay.Autosave_Slot_Index;
   begin
      if Hash = System.Null_Address or else not Valid_U32_Output (Out_Slot) then
         return Div_Err_Invalid;
      end if;
      Slot := Replay.Next_Autosave_Slot;
      Replay.Begin_Autosave (Slot, Tick, 0, Status);
      if Status = Div_Ok then
         declare
            Input : SHA256_Digest with Import, Address => Hash;
         begin
            Replay.Commit_Autosave (Slot, Tick, 0, Input, Status);
         end;
         if Status = Div_Ok then
            declare
               Output : U32 with Import, Address => Out_Slot;
            begin
               Output := U32 (Slot);
            end;
         else
            Replay.Abort_Autosave (Slot);
         end if;
      end if;
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Replay_Commit_Autosave;

   function Replay_Record_Checkpoint (Tick : U64; Hash : System.Address) return I32 is
      Status : I32;
   begin
      if Hash = System.Null_Address then return Div_Err_Invalid; end if;
      declare
         Input : SHA256_Digest with Import, Address => Hash;
      begin
         Replay.Record_Checkpoint (Tick, Input, Status);
      end;
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Replay_Record_Checkpoint;

   function Replay_Compare_Peer
     (Tick : U64; Peer_Hash, Out_Paused, Out_First_Div_Tick : System.Address) return I32 is
      Status : I32;
      Matched : Boolean;
   begin
      if Peer_Hash = System.Null_Address or else not Valid_U32_Output (Out_Paused)
        or else not Valid_U64_Output (Out_First_Div_Tick)
      then return Div_Err_Invalid; end if;
      declare
         Input : SHA256_Digest with Import, Address => Peer_Hash;
      begin
         Replay.Compare_Peer_Hash (Tick, Input, Matched, Status);
      end;
      if Status = Div_Ok or else Status = Div_Err_Checksum then
         declare
            Divergence : constant Replay.Divergence_State := Replay.Get_Divergence;
            Paused : U32 with Import, Address => Out_Paused;
            First_Tick : U64 with Import, Address => Out_First_Div_Tick;
         begin
            Paused := Boolean'Pos (Divergence.Simulation_Paused);
            First_Tick := Divergence.First_Divergent_Tick;
         end;
      end if;
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Replay_Compare_Peer;

   function Replay_Digest (Out_Hash : System.Address) return I32 is
      Digest : SHA256_Digest;
   begin
      if Out_Hash = System.Null_Address then return Div_Err_Invalid; end if;
      Replay.Compute_Digest (Digest);
      declare
         Output : SHA256_Digest with Import, Address => Out_Hash;
      begin
         Output := Digest;
      end;
      return Div_Ok;
   exception
      when others => return Div_Err_Internal;
   end Replay_Digest;
   procedure Campaign_Reset (Campaign_Id : U32) is
   begin
      Campaign.Reset (Campaign_Id);
   exception
      when others => null;
   end Campaign_Reset;

   function Campaign_Reset_To_Act (Campaign_Id, Target_Act : U32) return I32 is
      Status : I32;
   begin
      Campaign.Reset_To_Act (Campaign_Id, Target_Act, Status);
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Campaign_Reset_To_Act;

   function Campaign_Stage_Act
     (Target_Act, Story_Mask, Spawn_Zone : U32; X_Q16, Y_Q16 : I32) return I32
   is
      Status : I32;
   begin
      if Target_Act not in 1 .. 5 then return Div_Err_Bounds; end if;
      Campaign.Begin_Act_Stage
        (Campaign.Act_Number (Target_Act), Story_Mask, Spawn_Zone, X_Q16, Y_Q16, Status);
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Campaign_Stage_Act;

   function Campaign_Validate_And_Commit_Act
     (Assets_Ok, Story_Ok, Spawn_Ok : U32;
      Out_Active_Act, Out_Generation : System.Address) return I32
   is
      Status : I32;
   begin
      if not Valid_U32_Output (Out_Active_Act) or else
        not Valid_U32_Output (Out_Generation) then return Div_Err_Invalid; end if;
      if Assets_Ok > 1 or else Story_Ok > 1 or else Spawn_Ok > 1 then
         return Div_Err_Bounds;
      end if;
      Campaign.Validate_Act_Stage
        (Assets_Ok /= 0, Story_Ok /= 0, Spawn_Ok /= 0, Status);
      if Status = Div_Ok then Campaign.Commit_Act_Transition (Status); end if;
      if Status /= Div_Ok then
         Campaign.Abort_Act_Stage;
         return Status;
      end if;
      declare
         Act : U32 with Import, Address => Out_Active_Act;
         Generation : U32 with Import, Address => Out_Generation;
      begin
         Act := U32 (Campaign.Active_Act);
         Generation := Campaign.Act_Generation;
      end;
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Campaign_Validate_And_Commit_Act;

   function Campaign_Soulforge_Damage
     (Target_Slot, Amount : U32; Out_Lethal_Both, Out_Shared_Hp : System.Address)
      return I32
   is
      Status : I32;
      Lethal, Active, Alive : Boolean;
      HP, Max_HP : U32;
      Leader : Player_Index;
   begin
      if not Valid_U32_Output (Out_Lethal_Both) or else
        not Valid_U32_Output (Out_Shared_Hp) then return Div_Err_Invalid; end if;
      if Target_Slot > U32 (Player_Index'Last) then return Div_Err_Bounds; end if;
      Campaign.Apply_Shared_Damage (Player_Index (Target_Slot), Amount, Lethal, Status);
      if Status /= Div_Ok then return Status; end if;
      Campaign.Get_Soul_Forge_State (Active, HP, Max_HP, Alive, Leader);
      declare
         Lethal_Output : U32 with Import, Address => Out_Lethal_Both;
         HP_Output : U32 with Import, Address => Out_Shared_Hp;
      begin
         Lethal_Output := U32 (Boolean'Pos (Lethal));
         HP_Output := HP;
      end;
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Campaign_Soulforge_Damage;

   function Campaign_Soulforge_Sync (HP, Max_HP : U32) return I32 is
      Status : I32;
   begin
      Campaign.Sync_Soul_Forge (HP, Max_HP, Status);
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Campaign_Soulforge_Sync;

   procedure Legacy_Reset is
   begin
      Legacy.Reset;
   exception
      when others => null;
   end Legacy_Reset;

   function Legacy_Deserialize_And_Redeem
     (Buf : System.Address; Len : Interfaces.C.size_t;
      Out_Migrated, Out_Awarded_Gold, Out_Substituted_Count,
      Out_Enemy_Upscale_Pct : System.Address) return I32
   is
      Buffer : Byte_Array (0 .. Legacy.Max_Wire_Size - 1);
      Rec : Legacy.Legacy_V2_Record;
      Outcome : Legacy.Carryover_Outcome;
      Migrated : Boolean;
      Status : I32;
   begin
      if Buf = System.Null_Address or else not Valid_U32_Output (Out_Migrated)
        or else not Valid_U32_Output (Out_Awarded_Gold)
        or else not Valid_U32_Output (Out_Substituted_Count)
        or else not Valid_U32_Output (Out_Enemy_Upscale_Pct) then
         return Div_Err_Invalid;
      end if;
      if Len = 0 or else Len > Legacy.Max_Wire_Size then return Div_Err_Bounds; end if;
      declare
         Input : Byte_Array (0 .. Natural (Len) - 1) with Import, Address => Buf;
      begin
         Buffer (0 .. Natural (Len) - 1) := Input;
      end;
      Legacy.Deserialize_And_Migrate (Buffer (0 .. Natural (Len) - 1), Rec, Migrated, Status);
      if Status /= Div_Ok then return Status; end if;
      Legacy.Redeem_Legacy_Record (Rec, Outcome, Status);
      if Status /= Div_Ok then return Status; end if;
      declare
         M : U32 with Import, Address => Out_Migrated;
         Gold : U32 with Import, Address => Out_Awarded_Gold;
         Count : U32 with Import, Address => Out_Substituted_Count;
         Upscale : U32 with Import, Address => Out_Enemy_Upscale_Pct;
      begin
         M := U32 (Boolean'Pos (Migrated));
         Gold := Outcome.Awarded_Gold;
         Count := U32 (Outcome.Substituted_Count);
         Upscale := Outcome.Enemy_Upscale_Pct;
      end;
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Legacy_Deserialize_And_Redeem;

   function Legacy_Has_Receipt (Import_Id : U64; Out_Present : System.Address) return I32 is
   begin
      if not Valid_U32_Output (Out_Present) then return Div_Err_Invalid; end if;
      declare
         Output : U32 with Import, Address => Out_Present;
      begin
         Output := U32 (Boolean'Pos (Legacy.Has_Import_Receipt (Import_Id)));
      end;
      return Div_Ok;
   exception
      when others => return Div_Err_Internal;
   end Legacy_Has_Receipt;

   procedure Rifts_Reset (Seed : U64) is
   begin
      Rifts.Reset (Seed);
   exception
      when others => null;
   end Rifts_Reset;

   function Rifts_Generate_Floor
     (Seed : U64; Floor : U32; Out_Room_Count, Out_Wave_Count : System.Address)
      return I32
   is
      Status : I32;
   begin
      if not Valid_U32_Output (Out_Room_Count) or else
        not Valid_U32_Output (Out_Wave_Count) then return Div_Err_Invalid; end if;
      if Floor = 0 or else Floor > U32 (Positive'Last) then return Div_Err_Bounds; end if;
      Rifts.Generate_Floor (Seed, Positive (Floor), Status);
      if Status /= Div_Ok then return Status; end if;
      declare
         Rooms : U32 with Import, Address => Out_Room_Count;
         Waves : U32 with Import, Address => Out_Wave_Count;
      begin
         Rooms := U32 (Rifts.Get_Room_Count);
         Waves := U32 (Rifts.Get_Wave_Count);
      end;
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Rifts_Generate_Floor;

   procedure Randomizer_Reset is
   begin
      Randomizer.Reset;
   exception
      when others => null;
   end Randomizer_Reset;

   function Randomizer_Commit_Default (Seed : U64; Out_Reachable : System.Address)
      return I32
   is
      Reachable : Boolean;
      Status : I32;
   begin
      if not Valid_U32_Output (Out_Reachable) then return Div_Err_Invalid; end if;
      if Randomizer.Get_Node_Count = 0 then Randomizer.Load_Default_Campaign_Graph; end if;
      Randomizer.Commit_Seed (Seed, Reachable, Status);
      declare
         Output : U32 with Import, Address => Out_Reachable;
      begin
         Output := U32 (Boolean'Pos (Reachable));
      end;
      return Status;
   exception
      when others => return Div_Err_Internal;
   end Randomizer_Commit_Default;

   procedure QoL_Reset is
   begin
      QoL.Reset;
   exception
      when others => null;
   end QoL_Reset;

   function QoL_Add_Map_Note (Note_Id, Map_Id, Tile_X, Tile_Y, Icon_Id : U32) return I32 is
      Note : QoL.Map_Note;
      Status : I32;
   begin
      if Tile_X > U32 (Natural'Last) or else Tile_Y > U32 (Natural'Last) then
         return Div_Err_Bounds;
      end if;
      Note := (Note_Id => Note_Id, Map_Id => Map_Id, Tile_X => Natural (Tile_X),
               Tile_Y => Natural (Tile_Y), Icon_Id => Icon_Id,
               Label => [others => ' '], Active => True);
      QoL.Add_Map_Note (Note, Status);
      return Status;
   exception
      when others => return Div_Err_Internal;
   end QoL_Add_Map_Note;

   function QoL_Map_Note_Count (Out_Count : System.Address) return I32 is
   begin
      if not Valid_U32_Output (Out_Count) then return Div_Err_Invalid; end if;
      declare
         Output : U32 with Import, Address => Out_Count;
      begin
         Output := U32 (QoL.Get_Map_Note_Count);
      end;
      return Div_Ok;
   exception
      when others => return Div_Err_Internal;
   end QoL_Map_Note_Count;

   function Campaign_Digest (Out_Hash : System.Address) return I32 is
      Digest : SHA256_Digest;
   begin
      if Out_Hash = System.Null_Address then return Div_Err_Invalid; end if;
      Campaign.Compute_Digest (Digest);
      declare
         Output : SHA256_Digest with Import, Address => Out_Hash;
      begin
         Output := Digest;
      end;
      return Div_Ok;
   exception
      when others => return Div_Err_Internal;
   end Campaign_Digest;

   function Legacy_Digest (Out_Hash : System.Address) return I32 is
      Digest : SHA256_Digest;
   begin
      if Out_Hash = System.Null_Address then return Div_Err_Invalid; end if;
      Legacy.Compute_Digest (Digest);
      declare
         Output : SHA256_Digest with Import, Address => Out_Hash;
      begin
         Output := Digest;
      end;
      return Div_Ok;
   exception
      when others => return Div_Err_Internal;
   end Legacy_Digest;

   function Rifts_Digest (Out_Hash : System.Address) return I32 is
      Digest : SHA256_Digest;
   begin
      if Out_Hash = System.Null_Address then return Div_Err_Invalid; end if;
      Rifts.Compute_Digest (Digest);
      declare
         Output : SHA256_Digest with Import, Address => Out_Hash;
      begin
         Output := Digest;
      end;
      return Div_Ok;
   exception
      when others => return Div_Err_Internal;
   end Rifts_Digest;

   function Randomizer_Digest (Out_Hash : System.Address) return I32 is
      Digest : SHA256_Digest;
   begin
      if Out_Hash = System.Null_Address then return Div_Err_Invalid; end if;
      Randomizer.Compute_Digest (Digest);
      declare
         Output : SHA256_Digest with Import, Address => Out_Hash;
      begin
         Output := Digest;
      end;
      return Div_Ok;
   exception
      when others => return Div_Err_Internal;
   end Randomizer_Digest;

   function QoL_Digest (Out_Hash : System.Address) return I32 is
      Digest : SHA256_Digest;
   begin
      if Out_Hash = System.Null_Address then return Div_Err_Invalid; end if;
      QoL.Compute_Digest (Digest);
      declare
         Output : SHA256_Digest with Import, Address => Out_Hash;
      begin
         Output := Digest;
      end;
      return Div_Ok;
   exception
      when others => return Div_Err_Internal;
   end QoL_Digest;

   procedure QoL_Set_Controls (Esc_Closes, Loot_All, Pan_Speed_Pct : U32) is
      Flags : QoL.QoL_Flags := QoL.Get_QoL_Flags;
   begin
      Flags.Esc_Closes_Windows := Esc_Closes /= 0;
      Flags.Loot_All_Enabled := Loot_All /= 0;
      Flags.Camera_Pan_Speed_Pct :=
        Natural (U32'Max (50, U32'Min (300, Pan_Speed_Pct)));
      QoL.Set_QoL_Flags (Flags);
   exception
      when others => null;
   end QoL_Set_Controls;

   function QoL_Loot_All
     (Hero_Slot, Item_Count : U32;
      Out_Looted, Out_Remaining : System.Address) return I32
   is
      Looted, Remaining : Natural;
      Status : I32;
   begin
      if not Valid_U32_Output (Out_Looted)
        or else not Valid_U32_Output (Out_Remaining)
      then
         return Div_Err_Invalid;
      end if;
      if Hero_Slot not in 1 .. Max_Players
        or else Item_Count > U32 (Natural'Last)
      then
         return Div_Err_Bounds;
      end if;
      QoL.Loot_All_Batch
        (QoL.Hero_Slot (Hero_Slot), Natural (Item_Count), Looted, Remaining, Status);
      if Status = Div_Ok or else Status = Div_Err_Unsupported then
         declare
            Looted_Output : U32 with Import, Address => Out_Looted;
            Remaining_Output : U32 with Import, Address => Out_Remaining;
         begin
            Looted_Output := U32 (Looted);
            Remaining_Output := U32 (Remaining);
         end;
      end if;
      return Status;
   exception
      when others => return Div_Err_Internal;
   end QoL_Loot_All;
end Divinity.FFI;
