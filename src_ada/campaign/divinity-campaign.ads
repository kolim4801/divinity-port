package Divinity.Campaign with Preelaborate is
   subtype Act_Number is Positive range 1 .. 5;
   subtype Namespace_Buffer is Byte_Array (0 .. 15);

   type Campaign_Descriptor is record
      Namespace_Bytes : Namespace_Buffer;
      Namespace_Len : Natural range 0 .. Namespace_Buffer'Length;
      Act_Count : Act_Number;
      Default_Rules_Flags : U32;
      Uses_Soul_Forge, Allows_Dolls, Isolated_Museum : Boolean;
      Supports_Legacy_Import : Boolean;
   end record;

   procedure Get_Campaign_Descriptor
     (Campaign_Id : U32; Desc : out Campaign_Descriptor; Status : out I32);
   procedure Select_Campaign
     (Campaign_Id : U32; Rules_Flags : U32; Status : out I32);
   procedure Reset
     (Campaign_Id : U32 := Campaign_BD; Rules_Flags : U32 := Rule_Classic;
      Status : out I32);
   procedure Reset (Campaign_Id : U32 := Campaign_BD);
   procedure Reset_To_Act
     (Campaign_Id : U32; Target_Act : U32; Status : out I32);

   function Current_Campaign return U32;
   function Current_Rules_Flags return U32;
   function Active_Act return Act_Number;
   function Act_Generation return U32;
   function Is_Handle_Current (Generation : U32) return Boolean;

   type Act_Stage_Kind is (Stage_Idle, Stage_Staged, Stage_Validated);
   type Act_Commit_State is record
      Act_Idx : Act_Number;
      Story_Mask : U32;
      Spawn_Zone : U32;
      Spawn_X_Q16, Spawn_Y_Q16 : Q16_16;
      Generation : U32;
   end record;

   procedure Begin_Act_Stage
     (Target_Act : Act_Number; Story_Mask : U32; Spawn_Zone : U32;
      Spawn_X_Q16, Spawn_Y_Q16 : Q16_16; Status : out I32);
   procedure Validate_Act_Stage
     (Assets_Ok, Story_Ok, Spawn_Ok : Boolean; Status : out I32);
   procedure Commit_Act_Transition (Status : out I32);
   procedure Abort_Act_Stage;
   procedure Get_Committed_Act (State : out Act_Commit_State);
   function Get_Stage_State return Act_Stage_Kind;

   subtype Party_Slot is Player_Index;
   type Party_Role is
     (Role_None, Role_Paladin, Role_Death_Knight, Role_Summoning_Doll);
   type Doll_Kind_Type is
     (Doll_None, Doll_Skeleton, Doll_Imp, Doll_Demon, Doll_Spectral);
   type Party_Member_State is record
      Active, Alive : Boolean;
      Role : Party_Role;
      Owner : Player_Index;
      Doll : Doll_Kind_Type;
      HP, Max_HP : U32;
   end record;

   procedure Configure_Soul_Forge
     (Active : Boolean; Max_HP : U32; Leader : Player_Index; Status : out I32);
   procedure Set_Player_Active
     (Slot : Player_Index; Active : Boolean; Status : out I32);
   procedure Apply_Shared_Damage
     (Target_Slot : Player_Index; Amount : U32; Lethal_Both : out Boolean;
      Status : out I32);
   procedure Apply_Shared_Heal
     (Target_Slot : Player_Index; Amount : U32; Status : out I32);
   procedure Restore_Soul_Forged (Restore_HP : U32; Status : out I32);
   procedure Sync_Soul_Forge (HP, Max_HP : U32; Status : out I32);
   procedure Get_Party_Member
     (Slot : Player_Index; Member : out Party_Member_State);
   procedure Get_Soul_Forge_State
     (Active : out Boolean; Shared_HP, Shared_Max_HP : out U32;
      Both_Alive : out Boolean; Leader : out Player_Index);

   procedure Cast_Pause_Vote
     (Slot : Player_Index; Want_Pause : Boolean; Status : out I32);
   procedure Clear_Pause_Votes;
   function Get_Pause_Vote_Mask return U32;
   function Is_Tactical_Paused return Boolean;

   procedure Begin_Dialogue
     (Dialogue_Id : U32; Option_Count : Positive; Status : out I32);
   procedure Cast_Dialogue_Vote
     (Slot : Player_Index; Choice : Positive; Status : out I32);
   procedure Resolve_Dialogue
     (Resolved : out Boolean; Winning_Choice : out Natural;
      Tie_Broken : out Boolean; Winner_Slot : out Player_Index;
      Status : out I32);

   Doll_Unlock_Min_Act : constant Act_Number := 2;
   procedure Set_Summon_Context
     (Summon_Unlocked, Encounter_Allows_Dolls : Boolean; Status : out I32);
   procedure Summon_Doll
     (Slot : Player_Index; Owner : Player_Index; Kind : Doll_Kind_Type;
      Max_HP : U32; Status : out I32);
   procedure Dismiss_Doll (Slot : Player_Index; Status : out I32);

   procedure Compute_Digest (Digest : out SHA256_Digest);
end Divinity.Campaign;
