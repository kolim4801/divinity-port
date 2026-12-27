package Divinity.Rifts with Preelaborate is
   Generator_Version : constant U32 := 1;

   Max_Grid_W          : constant := 8;
   Max_Grid_H          : constant := 8;
   Max_Rooms           : constant := 16;
   Max_Portals         : constant := 6;
   Max_Waves           : constant := 4;
   Max_Spawns_Per_Wave : constant := 8;
   Max_Party           : constant := Max_Players;

   type Game_Origin is (Origin_DD1, Origin_BD);
   type Hero_Archetype is
     (Hero_Warrior, Hero_Survivor, Hero_Mage, Hero_Knight, Hero_Death_Knight);

   type Affix_Kind is
     (Affix_Hasted, Affix_Vampiric, Affix_Frostbound, Affix_Volatile,
      Affix_Armored, Affix_Arcane_Shield);
   type Affix_Set is array (Affix_Kind) of Boolean;

   type Boss_Mutator_Kind is
     (Mut_Twin_Echo, Mut_Blood_Frenzy, Mut_Gravity_Well, Mut_Soul_Mirror);
   type Mutator_Set is array (Boss_Mutator_Kind) of Boolean;

   type Room_Kind is
     (Room_Empty, Room_Start, Room_Combat, Room_Treasure, Room_Shrine, Room_Boss);

   type Hero_Input is record
      Origin : Game_Origin;
      Archetype : Hero_Archetype;
      Raw_Level, Raw_HP, Raw_MP, Raw_Stam : I32;
      Raw_Str, Raw_Dex, Raw_Int, Raw_Con : I32;
      Raw_Armor, Raw_Resist_Avg : I32;
   end record;

   type Projected_Hero is record
      Origin : Game_Origin := Origin_DD1;
      Archetype : Hero_Archetype := Hero_Warrior;
      Norm_Level, Norm_HP, Norm_MP, Norm_Stam : I32 := 0;
      Norm_Str, Norm_Dex, Norm_Int, Norm_Con : I32 := 0;
      Norm_Armor, Norm_Resist : I32 := 0;
      Power_Score : U32 := 0;
      Active : Boolean := False;
   end record;

   type Party_Array is array (1 .. Max_Party) of Hero_Input;

   type Rift_Room is record
      Kind : Room_Kind := Room_Empty;
      Grid_X, Grid_Y, Width, Height : Natural := 0;
      Door_Mask : U8 := 0;
      Cleared, Active : Boolean := False;
   end record;

   type Rift_Portal is record
      From_Room, To_Room : Natural := 0;
      Floor_Delta : I32 := 0;
      Active : Boolean := False;
   end record;

   type Spawn_Entry is record
      Tier : Positive := 1;
      HP, Damage : Natural := 0;
      Is_Boss : Boolean := False;
      Affixes : Affix_Set := [others => False];
      Mutators : Mutator_Set := [others => False];
      Active : Boolean := False;
   end record;

   type Spawn_Array is array (1 .. Max_Spawns_Per_Wave) of Spawn_Entry;
   type Spawn_Wave is record
      Room_Index : Natural := 0;
      Count : Natural range 0 .. Max_Spawns_Per_Wave := 0;
      Entries : Spawn_Array;
      Active : Boolean := False;
   end record;

   subtype Seed_Code is String (1 .. 24);

   type Rift_Save_Scope is record
      Campaign_Id : U32 := Campaign_Rift;
      Scope_Id : U64;
      Generator_Version : U32;
      Seed : U64;
      Current_Floor : Positive;
      Cleared_Floors, Best_Floor : Natural;
      Party_Count : Positive;
      State_Digest : SHA256_Digest;
      Valid : Boolean;
   end record;

   procedure Reset (Seed : U64 := 1);
   procedure Configure_Party (Count : Positive; Heroes : Party_Array; Status : out I32);

   procedure Generate_Floor (Seed : U64; Floor : Positive; Status : out I32);
   procedure Clear_Room (Index : Positive; Status : out I32);
   procedure Advance_Floor (Status : out I32);

   procedure Encode_Seed_Code
     (Seed : U64; Floor, Party_Count : Positive; Code : out Seed_Code; Status : out I32);
   procedure Decode_Seed_Code
     (Code : Seed_Code; Version : out U32; Seed : out U64;
      Floor, Party_Count : out Positive; Status : out I32);

   procedure Get_Save_Scope (Scope : out Rift_Save_Scope);

   function Get_Seed return U64;
   function Get_Current_Floor return Positive;
   function Get_Party_Count return Natural;
   function Get_Room_Count return Natural;
   function Get_Portal_Count return Natural;
   function Get_Wave_Count return Natural;

   procedure Get_Projected_Hero (Slot : Positive; Hero : out Projected_Hero; Status : out I32);
   procedure Get_Room (Index : Positive; Room : out Rift_Room; Status : out I32);
   procedure Get_Portal (Index : Positive; Portal : out Rift_Portal; Status : out I32);
   procedure Get_Wave (Index : Positive; Wave : out Spawn_Wave; Status : out I32);
   procedure Compute_Digest (Digest : out SHA256_Digest);
end Divinity.Rifts;
