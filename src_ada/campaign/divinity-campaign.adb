with Interfaces; use Interfaces;

package body Divinity.Campaign is
   Descriptors : constant array (Campaign_DD1 .. Campaign_Rift)
     of Campaign_Descriptor :=
     [Campaign_DD1 =>
        (Namespace_Bytes => [16#64#, 16#64#, 16#31#, others => 0],
         Namespace_Len => 3, Act_Count => 1,
         Default_Rules_Flags => Rule_Classic, Uses_Soul_Forge => False,
         Allows_Dolls => False, Isolated_Museum => False,
         Supports_Legacy_Import => False),
      Campaign_BD =>
        (Namespace_Bytes => [16#62#, 16#64#, others => 0],
         Namespace_Len => 2, Act_Count => 5,
         Default_Rules_Flags => Rule_Classic, Uses_Soul_Forge => True,
         Allows_Dolls => True, Isolated_Museum => False,
         Supports_Legacy_Import => True),
      Campaign_LMK_Museum =>
        (Namespace_Bytes =>
           [16#6C#, 16#6D#, 16#6B#, 16#5F#, 16#6D#, 16#75#, 16#73#,
            16#65#, 16#75#, 16#6D#, others => 0],
         Namespace_Len => 10, Act_Count => 1,
         Default_Rules_Flags => Rule_Classic, Uses_Soul_Forge => False,
         Allows_Dolls => False, Isolated_Museum => True,
         Supports_Legacy_Import => False),
      Campaign_Rift =>
        (Namespace_Bytes =>
           [16#65#, 16#6E#, 16#64#, 16#6C#, 16#65#, 16#73#, 16#73#,
            16#5F#, 16#72#, 16#69#, 16#66#, 16#74#, others => 0],
         Namespace_Len => 12, Act_Count => 1,
         Default_Rules_Flags => Rule_Endless_Rift, Uses_Soul_Forge => False,
         Allows_Dolls => False, Isolated_Museum => False,
         Supports_Legacy_Import => False)];

   subtype Human_Slot is Party_Slot range 0 .. 1;
   subtype Doll_Slot is Party_Slot range 2 .. 3;
   type Party_Array is array (Party_Slot) of Party_Member_State;

   Empty_Member : constant Party_Member_State :=
     (Active => False, Alive => False, Role => Role_None, Owner => 0,
      Doll => Doll_None, HP => 0, Max_HP => 0);
   Initial_Party : constant Party_Array :=
     [0 => (True, True, Role_Paladin, 0, Doll_None, 100, 100),
      1 => (True, True, Role_Death_Knight, 1, Doll_None, 100, 100),
      others => (False, False, Role_None, 0, Doll_None, 0, 0)];

   Empty_Act : constant Act_Commit_State :=
     (Act_Idx => 1, Story_Mask => 0, Spawn_Zone => 0, Spawn_X_Q16 => 0,
      Spawn_Y_Q16 => 0, Generation => 0);
   Initial_Act : constant Act_Commit_State :=
     (Act_Idx => 1, Story_Mask => 0, Spawn_Zone => 0, Spawn_X_Q16 => 0,
      Spawn_Y_Q16 => 0, Generation => 1);

   Max_Dialogue_Options : constant := 8;
   subtype Dialogue_Choice is Natural range 0 .. Max_Dialogue_Options;
   type Dialogue_Votes is array (Human_Slot) of Dialogue_Choice;
   type Dialogue_State is record
      Active : Boolean := False;
      Id : U32 := 0;
      Option_Count : Dialogue_Choice := 0;
      Votes : Dialogue_Votes := [others => 0];
   end record;

   type Campaign_State is record
      Id : U32 := Campaign_BD;
      Rules_Flags : U32 := Rule_Classic;
      Committed : Act_Commit_State := Initial_Act;
      Stage : Act_Stage_Kind := Stage_Idle;
      Pending : Act_Commit_State := Empty_Act;
      Party : Party_Array := Initial_Party;
      Soul_Forge_Active : Boolean := True;
      Shared_HP, Shared_Max_HP : U32 := 100;
      Leader : Human_Slot := Human_Slot'First;
      Pause_Mask : U32 := 0;
      Dialogue : Dialogue_State;
      Summon_Unlocked, Encounter_Allows_Dolls : Boolean := False;
   end record;

   Data : Campaign_State :=
     (Id => Campaign_BD, Rules_Flags => Rule_Classic,
      Committed => (1, 0, 0, 0, 0, 1), Stage => Stage_Idle,
      Pending => (1, 0, 0, 0, 0, 0),
      Party => [0 => (True, True, Role_Paladin, 0, Doll_None, 100, 100),
                1 => (True, True, Role_Death_Knight, 1, Doll_None, 100, 100),
                others => (False, False, Role_None, 0, Doll_None, 0, 0)],
      Soul_Forge_Active => True, Shared_HP => 100, Shared_Max_HP => 100,
      Leader => Human_Slot'First, Pause_Mask => 0,
      Dialogue => (False, 0, 0, [others => 0]),
      Summon_Unlocked => False, Encounter_Allows_Dolls => False);

   procedure Get_Campaign_Descriptor
     (Campaign_Id : U32; Desc : out Campaign_Descriptor; Status : out I32)
   is
   begin
      if Campaign_Id not in Descriptors'Range then
         Desc := (Namespace_Bytes => [others => 0], Namespace_Len => 0,
                  Act_Count => 1, Default_Rules_Flags => Rule_Classic,
                  others => False);
         Status := Div_Err_Invalid;
      else
         Desc := Descriptors (Campaign_Id);
         Status := Div_Ok;
      end if;
   end Get_Campaign_Descriptor;

   procedure Select_Campaign
     (Campaign_Id : U32; Rules_Flags : U32; Status : out I32)
   is
      Generation : constant U32 := Data.Committed.Generation;
   begin
      if Campaign_Id not in Descriptors'Range
        or else (Rules_Flags and not Rule_Mask) /= 0
      then
         Status := Div_Err_Invalid;
         return;
      elsif Generation = U32'Last then
         Status := Div_Err_Bounds;
         return;
      end if;

      Data := (Id => Campaign_Id, Rules_Flags => Rules_Flags, others => <>);
      Data.Committed.Generation := Generation + 1;
      if not Descriptors (Campaign_Id).Uses_Soul_Forge then
         Data.Soul_Forge_Active := False;
         Data.Shared_HP := 0;
         Data.Shared_Max_HP := 0;
         Data.Party (1).Active := False;
      end if;
      Status := Div_Ok;
   end Select_Campaign;

   procedure Reset
     (Campaign_Id : U32 := Campaign_BD; Rules_Flags : U32 := Rule_Classic;
      Status : out I32)
     renames Select_Campaign;

   procedure Reset (Campaign_Id : U32 := Campaign_BD) is
      Status : I32;
   begin
      if Campaign_Id in Descriptors'Range then
         Select_Campaign
           (Campaign_Id, Descriptors (Campaign_Id).Default_Rules_Flags, Status);
      end if;
   end Reset;

   procedure Reset_To_Act
     (Campaign_Id : U32; Target_Act : U32; Status : out I32)
   is
      Next_Data : Campaign_State;
   begin
      if Campaign_Id not in Descriptors'Range then
         Status := Div_Err_Invalid;
         return;
      end if;
      if Target_Act /= 0 then
         if Target_Act not in 1 .. 5
           or else Act_Number (Target_Act) > Descriptors (Campaign_Id).Act_Count
         then
            Status := Div_Err_Bounds;
            return;
         end if;
      end if;
      if Data.Committed.Generation = U32'Last
        or else (Target_Act /= 0
                 and then Data.Committed.Generation >= U32'Last - 1)
      then
         Status := Div_Err_Bounds;
         return;
      end if;
      Next_Data :=
        (Id => Campaign_Id,
         Rules_Flags => Descriptors (Campaign_Id).Default_Rules_Flags,
         others => <>);
      Next_Data.Committed.Generation := Data.Committed.Generation + 1;
      if not Descriptors (Campaign_Id).Uses_Soul_Forge then
         Next_Data.Soul_Forge_Active := False;
         Next_Data.Shared_HP := 0;
         Next_Data.Shared_Max_HP := 0;
         Next_Data.Party (1).Active := False;
      end if;
      if Target_Act /= 0 then
         Next_Data.Committed :=
           (Act_Idx => Act_Number (Target_Act), Story_Mask => 0,
            Spawn_Zone => Target_Act, Spawn_X_Q16 => 0, Spawn_Y_Q16 => 0,
            Generation => Next_Data.Committed.Generation + 1);
      end if;
      Data := Next_Data;
      Status := Div_Ok;
   end Reset_To_Act;

   function Current_Campaign return U32 is (Data.Id);
   function Current_Rules_Flags return U32 is (Data.Rules_Flags);
   function Active_Act return Act_Number is (Data.Committed.Act_Idx);
   function Act_Generation return U32 is (Data.Committed.Generation);
   function Is_Handle_Current (Generation : U32) return Boolean is
     (Generation = Act_Generation);

   procedure Begin_Act_Stage
     (Target_Act : Act_Number; Story_Mask : U32; Spawn_Zone : U32;
      Spawn_X_Q16, Spawn_Y_Q16 : Q16_16; Status : out I32)
   is
   begin
      if Data.Stage /= Stage_Idle or else Spawn_Zone = 0 then
         Status := Div_Err_Invalid;
      elsif Target_Act > Descriptors (Data.Id).Act_Count then
         Status := Div_Err_Bounds;
      else
         Data.Pending :=
           (Target_Act, Story_Mask, Spawn_Zone, Spawn_X_Q16, Spawn_Y_Q16, 0);
         Data.Stage := Stage_Staged;
         Status := Div_Ok;
      end if;
   end Begin_Act_Stage;

   procedure Validate_Act_Stage
     (Assets_Ok, Story_Ok, Spawn_Ok : Boolean; Status : out I32)
   is
   begin
      if Data.Stage = Stage_Staged and then Assets_Ok and then Story_Ok
        and then Spawn_Ok
      then
         Data.Stage := Stage_Validated;
         Status := Div_Ok;
      else
         Status := Div_Err_Invalid;
      end if;
   end Validate_Act_Stage;

   procedure Dismiss_All_Dolls is
   begin
      Data.Party (Doll_Slot) := [others => Empty_Member];
   end Dismiss_All_Dolls;

   procedure Commit_Act_Transition (Status : out I32) is
   begin
      if Data.Stage /= Stage_Validated then
         Status := Div_Err_Invalid;
      elsif Data.Committed.Generation = U32'Last then
         Status := Div_Err_Bounds;
      else
         Data.Pending.Generation := Data.Committed.Generation + 1;
         Data.Committed := Data.Pending;
         Abort_Act_Stage;
         Dismiss_All_Dolls;
         Data.Encounter_Allows_Dolls := False;
         Clear_Pause_Votes;
         Data.Dialogue := (others => <>);
         Status := Div_Ok;
      end if;
   end Commit_Act_Transition;

   procedure Abort_Act_Stage is
   begin
      Data.Pending := Empty_Act;
      Data.Stage := Stage_Idle;
   end Abort_Act_Stage;

   procedure Get_Committed_Act (State : out Act_Commit_State) is
   begin
      State := Data.Committed;
   end Get_Committed_Act;

   function Get_Stage_State return Act_Stage_Kind is (Data.Stage);

   procedure Configure_Soul_Forge
     (Active : Boolean; Max_HP : U32; Leader : Player_Index; Status : out I32)
   is
   begin
      if Max_HP = 0 or else Leader not in Human_Slot then
         Status := Div_Err_Invalid;
      elsif Active and then not Descriptors (Data.Id).Uses_Soul_Forge then
         Status := Div_Err_Unsupported;
      else
         Data.Soul_Forge_Active := Active;
         Data.Shared_HP := Max_HP;
         Data.Shared_Max_HP := Max_HP;
         Data.Leader := Leader;
         Data.Party (0) := (True, True, Role_Paladin, 0, Doll_None, Max_HP, Max_HP);
         if Active then
            Data.Party (1).Active := True;
         end if;
         Data.Party (1).Alive := True;
         Data.Party (1).Role := Role_Death_Knight;
         Data.Party (1).Owner := 1;
         Data.Party (1).Doll := Doll_None;
         Data.Party (1).HP := Max_HP;
         Data.Party (1).Max_HP := Max_HP;
         Status := Div_Ok;
      end if;
   end Configure_Soul_Forge;

   function Player_Bit (Slot : Human_Slot) return U32 is (Shift_Left (1, Slot));

   procedure Set_Player_Active
     (Slot : Player_Index; Active : Boolean; Status : out I32)
   is
   begin
      if Slot not in Human_Slot or else (Slot = 0 and then not Active) then
         Status := Div_Err_Invalid;
         return;
      end if;

      Data.Party (Slot).Active := Active;
      if not Active then
         Data.Pause_Mask := Data.Pause_Mask and not Player_Bit (Slot);
         Data.Dialogue.Votes (Slot) := 0;
         for Doll in Doll_Slot loop
            if Data.Party (Doll).Active and then Data.Party (Doll).Owner = Slot
            then
               Data.Party (Doll) := Empty_Member;
            end if;
         end loop;
      end if;
      Status := Div_Ok;
   end Set_Player_Active;

   procedure Set_Shared_HP (HP : U32) is
   begin
      Data.Shared_HP := HP;
      for Slot in Human_Slot loop
         Data.Party (Slot).HP := HP;
         Data.Party (Slot).Alive := HP /= 0;
      end loop;
   end Set_Shared_HP;

   procedure Apply_Shared_Damage
     (Target_Slot : Player_Index; Amount : U32; Lethal_Both : out Boolean;
      Status : out I32)
   is
      Member : Party_Member_State renames Data.Party (Target_Slot);
   begin
      Lethal_Both := False;
      if not Member.Active or else not Member.Alive then
         Status := Div_Err_Invalid;
         return;
      end if;

      if Data.Soul_Forge_Active and then Target_Slot in Human_Slot then
         Set_Shared_HP (Data.Shared_HP - U32'Min (Amount, Data.Shared_HP));
         Lethal_Both := Data.Shared_HP = 0;
         if Lethal_Both then
            Dismiss_All_Dolls;
         end if;
      else
         Member.HP := Member.HP - U32'Min (Amount, Member.HP);
         Member.Alive := Member.HP /= 0;
      end if;
      Status := Div_Ok;
   end Apply_Shared_Damage;

   procedure Sync_Soul_Forge (HP, Max_HP : U32; Status : out I32) is
      Clamped_HP : U32;
   begin
      if not Data.Soul_Forge_Active or else Max_HP = 0 then
         Status := Div_Err_Invalid;
         return;
      end if;
      Clamped_HP := U32'Min (HP, Max_HP);
      Data.Shared_Max_HP := Max_HP;
      Data.Shared_HP := Clamped_HP;
      for Slot in Human_Slot loop
         Data.Party (Slot).Max_HP := Max_HP;
         Data.Party (Slot).HP := Clamped_HP;
         Data.Party (Slot).Alive := Clamped_HP /= 0;
      end loop;
      Status := Div_Ok;
   end Sync_Soul_Forge;

   procedure Apply_Shared_Heal
     (Target_Slot : Player_Index; Amount : U32; Status : out I32)
   is
      Member : Party_Member_State renames Data.Party (Target_Slot);
   begin
      if not Member.Active or else not Member.Alive then
         Status := Div_Err_Invalid;
         return;
      end if;

      if Data.Soul_Forge_Active and then Target_Slot in Human_Slot then
         Set_Shared_HP
           (Data.Shared_HP + U32'Min (Amount, Data.Shared_Max_HP - Data.Shared_HP));
      else
         Member.HP := Member.HP + U32'Min (Amount, Member.Max_HP - Member.HP);
      end if;
      Status := Div_Ok;
   end Apply_Shared_Heal;

   procedure Restore_Soul_Forged (Restore_HP : U32; Status : out I32) is
   begin
      if not Data.Soul_Forge_Active or else Restore_HP = 0 then
         Status := Div_Err_Invalid;
      else
         Set_Shared_HP (U32'Min (Restore_HP, Data.Shared_Max_HP));
         Status := Div_Ok;
      end if;
   end Restore_Soul_Forged;

   procedure Get_Party_Member
     (Slot : Player_Index; Member : out Party_Member_State)
   is
   begin
      Member := Data.Party (Slot);
   end Get_Party_Member;

   procedure Get_Soul_Forge_State
     (Active : out Boolean; Shared_HP, Shared_Max_HP : out U32;
      Both_Alive : out Boolean; Leader : out Player_Index)
   is
   begin
      Active := Data.Soul_Forge_Active;
      Shared_HP := Data.Shared_HP;
      Shared_Max_HP := Data.Shared_Max_HP;
      Both_Alive := Data.Party (0).Alive and then Data.Party (1).Alive;
      Leader := Data.Leader;
   end Get_Soul_Forge_State;

   procedure Cast_Pause_Vote
     (Slot : Player_Index; Want_Pause : Boolean; Status : out I32)
   is
   begin
      if Slot not in Human_Slot then
         Status := Div_Err_Unsupported;
      elsif not Data.Party (Slot).Active then
         Status := Div_Err_Invalid;
      else
         if Want_Pause then
            Data.Pause_Mask := Data.Pause_Mask or Player_Bit (Slot);
         else
            Data.Pause_Mask := Data.Pause_Mask and not Player_Bit (Slot);
         end if;
         Status := Div_Ok;
      end if;
   end Cast_Pause_Vote;

   procedure Clear_Pause_Votes is
   begin
      Data.Pause_Mask := 0;
   end Clear_Pause_Votes;

   function Get_Pause_Vote_Mask return U32 is (Data.Pause_Mask);

   function Is_Tactical_Paused return Boolean is
      Active_Mask : U32 := 0;
   begin
      for Slot in Human_Slot loop
         if Data.Party (Slot).Active then
            Active_Mask := Active_Mask or Player_Bit (Slot);
         end if;
      end loop;
      return Active_Mask /= 0 and then (Data.Pause_Mask and Active_Mask) = Active_Mask;
   end Is_Tactical_Paused;

   procedure Begin_Dialogue
     (Dialogue_Id : U32; Option_Count : Positive; Status : out I32)
   is
   begin
      if Option_Count > Max_Dialogue_Options then
         Status := Div_Err_Bounds;
      else
         Data.Dialogue :=
           (Active => True, Id => Dialogue_Id, Option_Count => Option_Count,
            Votes => [others => 0]);
         Status := Div_Ok;
      end if;
   end Begin_Dialogue;

   procedure Cast_Dialogue_Vote
     (Slot : Player_Index; Choice : Positive; Status : out I32)
   is
   begin
      if Slot not in Human_Slot then
         Status := Div_Err_Unsupported;
      elsif not Data.Party (Slot).Active or else not Data.Dialogue.Active then
         Status := Div_Err_Invalid;
      elsif Choice > Data.Dialogue.Option_Count then
         Status := Div_Err_Bounds;
      else
         Data.Dialogue.Votes (Slot) := Choice;
         Status := Div_Ok;
      end if;
   end Cast_Dialogue_Vote;

   procedure Resolve_Dialogue
     (Resolved : out Boolean; Winning_Choice : out Natural;
      Tie_Broken : out Boolean; Winner_Slot : out Player_Index; Status : out I32)
   is
      Votes : Dialogue_Votes renames Data.Dialogue.Votes;
      P1_Voted : constant Boolean := Data.Party (0).Active and then Votes (0) /= 0;
      P2_Voted : constant Boolean := Data.Party (1).Active and then Votes (1) /= 0;
   begin
      Resolved := False;
      Winning_Choice := 0;
      Tie_Broken := False;
      Winner_Slot := Human_Slot'First;
      if not Data.Dialogue.Active or else not (P1_Voted or P2_Voted) then
         Status := Div_Err_Invalid;
         return;
      end if;

      if P1_Voted and then P2_Voted and then Votes (0) /= Votes (1) then
         Tie_Broken := True;
         Winner_Slot := Data.Leader;
      elsif not P1_Voted then
         Winner_Slot := 1;
      end if;
      Winning_Choice := Votes (Winner_Slot);
      Data.Dialogue := (others => <>);
      Resolved := True;
      Status := Div_Ok;
   end Resolve_Dialogue;

   procedure Set_Summon_Context
     (Summon_Unlocked, Encounter_Allows_Dolls : Boolean; Status : out I32)
   is
   begin
      if not Descriptors (Data.Id).Allows_Dolls then
         Status := Div_Err_Unsupported;
      else
         Data.Summon_Unlocked := Summon_Unlocked;
         Data.Encounter_Allows_Dolls := Encounter_Allows_Dolls;
         if not (Summon_Unlocked and Encounter_Allows_Dolls) then
            Dismiss_All_Dolls;
         end if;
         Status := Div_Ok;
      end if;
   end Set_Summon_Context;

   procedure Summon_Doll
     (Slot : Player_Index; Owner : Player_Index; Kind : Doll_Kind_Type;
      Max_HP : U32; Status : out I32)
   is
   begin
      if Slot not in Doll_Slot or else Owner not in Human_Slot
        or else Kind = Doll_None or else Max_HP = 0
      then
         Status := Div_Err_Invalid;
      elsif Data.Party (Slot).Active then
         Status := Div_Err_Duplicate;
      elsif not Descriptors (Data.Id).Allows_Dolls
        or else Active_Act < Doll_Unlock_Min_Act
        or else not Data.Summon_Unlocked or else not Data.Encounter_Allows_Dolls
      then
         Status := Div_Err_Unsupported;
      elsif not Data.Party (Owner).Active or else not Data.Party (Owner).Alive then
         Status := Div_Err_Invalid;
      else
         Data.Party (Slot) :=
           (True, True, Role_Summoning_Doll, Owner, Kind, Max_HP, Max_HP);
         Status := Div_Ok;
      end if;
   end Summon_Doll;

   procedure Dismiss_Doll (Slot : Player_Index; Status : out I32) is
   begin
      if Slot not in Doll_Slot or else not Data.Party (Slot).Active then
         Status := Div_Err_Invalid;
      else
         Data.Party (Slot) := Empty_Member;
         Status := Div_Ok;
      end if;
   end Dismiss_Doll;

   subtype Hash_Index is Natural range 0 .. 7;
   type Hash_Words is array (Hash_Index) of U32;
   type Round_Words is array (0 .. 63) of U32;

   Initial_Hash : constant Hash_Words :=
     [16#6A09E667#, 16#BB67AE85#, 16#3C6EF372#, 16#A54FF53A#,
      16#510E527F#, 16#9B05688C#, 16#1F83D9AB#, 16#5BE0CD19#];

   Round_Constants : constant Round_Words :=
     [16#428A2F98#, 16#71374491#, 16#B5C0FBCF#, 16#E9B5DBA5#,
      16#3956C25B#, 16#59F111F1#, 16#923F82A4#, 16#AB1C5ED5#,
      16#D807AA98#, 16#12835B01#, 16#243185BE#, 16#550C7DC3#,
      16#72BE5D74#, 16#80DEB1FE#, 16#9BDC06A7#, 16#C19BF174#,
      16#E49B69C1#, 16#EFBE4786#, 16#0FC19DC6#, 16#240CA1CC#,
      16#2DE92C6F#, 16#4A7484AA#, 16#5CB0A9DC#, 16#76F988DA#,
      16#983E5152#, 16#A831C66D#, 16#B00327C8#, 16#BF597FC7#,
      16#C6E00BF3#, 16#D5A79147#, 16#06CA6351#, 16#14292967#,
      16#27B70A85#, 16#2E1B2138#, 16#4D2C6DFC#, 16#53380D13#,
      16#650A7354#, 16#766A0ABB#, 16#81C2C92E#, 16#92722C85#,
      16#A2BFE8A1#, 16#A81A664B#, 16#C24B8B70#, 16#C76C51A3#,
      16#D192E819#, 16#D6990624#, 16#F40E3585#, 16#106AA070#,
      16#19A4C116#, 16#1E376C08#, 16#2748774C#, 16#34B0BCB5#,
      16#391C0CB3#, 16#4ED8AA4A#, 16#5B9CCA4F#, 16#682E6FF3#,
      16#748F82EE#, 16#78A5636F#, 16#84C87814#, 16#8CC70208#,
      16#90BEFFFA#, 16#A4506CEB#, 16#BEF9A3F7#, 16#C67178F2#];

   --  The input block doubles as the rolling 16-word message schedule.
   type Block_Words is array (0 .. 15) of U32;
   type Hash_Ctx is record
      Hash : Hash_Words := Initial_Hash;
      Words : Block_Words;
      Used : Natural range 0 .. 15 := 0;
      Bits : U64 := 0;
   end record;

   procedure Compress (Ctx : in out Hash_Ctx) is
      Words : Block_Words renames Ctx.Words;
      Hash : Hash_Words renames Ctx.Hash;
      A : U32 := Hash (0);
      B : U32 := Hash (1);
      C : U32 := Hash (2);
      D : U32 := Hash (3);
      E : U32 := Hash (4);
      F : U32 := Hash (5);
      G : U32 := Hash (6);
      H : U32 := Hash (7);
      S0, S1, T1, T2 : U32;
      Slot : Natural range 0 .. 15;
   begin
      for Index in Round_Constants'Range loop
         Slot := Index mod 16;
         if Index >= 16 then
            T1 := Words ((Index - 15) mod 16);
            T2 := Words ((Index - 2) mod 16);
            S0 := Rotate_Right (T1, 7) xor Rotate_Right (T1, 18)
              xor Shift_Right (T1, 3);
            S1 := Rotate_Right (T2, 17) xor Rotate_Right (T2, 19)
              xor Shift_Right (T2, 10);
            Words (Slot) := Words (Slot) + S0 + Words ((Index - 7) mod 16) + S1;
         end if;
         S0 := Rotate_Right (A, 2) xor Rotate_Right (A, 13) xor Rotate_Right (A, 22);
         S1 := Rotate_Right (E, 6) xor Rotate_Right (E, 11) xor Rotate_Right (E, 25);
         T1 := H + S1 + ((E and F) xor ((not E) and G))
           + Round_Constants (Index) + Words (Slot);
         T2 := S0 + ((A and B) xor (A and C) xor (B and C));
         H := G;
         G := F;
         F := E;
         E := D + T1;
         D := C;
         C := B;
         B := A;
         A := T1 + T2;
      end loop;
      Hash := [Hash (0) + A, Hash (1) + B, Hash (2) + C, Hash (3) + D,
               Hash (4) + E, Hash (5) + F, Hash (6) + G, Hash (7) + H];
   end Compress;

   procedure Compute_Digest (Digest : out SHA256_Digest) is
      Ctx : Hash_Ctx;
      Message_Bits : U64;
      Cursor : Natural := 0;

      --  Canonical fields use big-endian 32-bit words in declaration order.
      procedure Put (Word : U32) is
      begin
         Ctx.Words (Ctx.Used) := Word;
         Ctx.Bits := Ctx.Bits + 32;
         if Ctx.Used = 15 then
            Compress (Ctx);
            Ctx.Used := 0;
         else
            Ctx.Used := Ctx.Used + 1;
         end if;
      end Put;

      procedure Put_Act (Act : Act_Commit_State) is
      begin
         Put (U32 (Act.Act_Idx));
         Put (Act.Story_Mask);
         Put (Act.Spawn_Zone);
         Put (U32'Mod (Act.Spawn_X_Q16));
         Put (U32'Mod (Act.Spawn_Y_Q16));
         Put (Act.Generation);
      end Put_Act;
   begin
      Put (16#4341_4D50#);  --  CAMP domain tag
      Put (Data.Id);
      Put (Data.Rules_Flags);
      Put_Act (Data.Committed);
      Put (Act_Stage_Kind'Pos (Data.Stage));
      Put_Act (Data.Pending);
      for Member of Data.Party loop
         Put (Boolean'Pos (Member.Active));
         Put (Boolean'Pos (Member.Alive));
         Put (Party_Role'Pos (Member.Role));
         Put (U32 (Member.Owner));
         Put (Doll_Kind_Type'Pos (Member.Doll));
         Put (Member.HP);
         Put (Member.Max_HP);
      end loop;
      Put (Boolean'Pos (Data.Soul_Forge_Active));
      Put (Data.Shared_HP);
      Put (Data.Shared_Max_HP);
      Put (U32 (Data.Leader));
      Put (Data.Pause_Mask);
      Put (Boolean'Pos (Data.Dialogue.Active));
      Put (Data.Dialogue.Id);
      Put (U32 (Data.Dialogue.Option_Count));
      for Vote of Data.Dialogue.Votes loop
         Put (U32 (Vote));
      end loop;
      Put (Boolean'Pos (Data.Summon_Unlocked));
      Put (Boolean'Pos (Data.Encounter_Allows_Dolls));

      Message_Bits := Ctx.Bits;
      Put (16#8000_0000#);
      while Ctx.Used /= 14 loop
         Put (0);
      end loop;
      Put (U32 (Shift_Right (Message_Bits, 32)));
      Put (U32'Mod (Message_Bits));
      for Word of Ctx.Hash loop
         for Index in reverse 0 .. 3 loop
            Digest.Bytes (Cursor) := U8'Mod (Shift_Right (Word, Index * 8));
            Cursor := Cursor + 1;
         end loop;
      end loop;
   end Compute_Digest;
end Divinity.Campaign;
