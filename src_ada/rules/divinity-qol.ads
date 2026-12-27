package Divinity.QoL with Preelaborate is
   Max_Inventory_Slots : constant := 32;
   Max_Stash_Slots     : constant := 48;
   Max_Potion_Stack    : constant := 99;
   Max_Loadouts        : constant := 4;
   Max_Quests          : constant := 32;
   Max_Map_Pins        : constant := 32;
   Max_Map_Notes       : constant := 32;

   type Item_Category is (Tab_Weapon, Tab_Armor, Tab_Potion, Tab_Scroll, Tab_Key, Tab_Misc);
   type Rarity_Kind is (Rarity_Common, Rarity_Magic, Rarity_Rare, Rarity_Unique);

   type QoL_Flags is record
      Loot_Highlight : Boolean := True;
      Auto_Pickup_Gold, Auto_Pickup_Potions : Boolean := False;
      Esc_Closes_Windows : Boolean := True;
      Loot_All_Enabled : Boolean := True;
      Camera_Pan_Speed_Pct : Natural range 50 .. 300 := 100;
   end record;

   type Inventory_Item is record
      Item_Id : U32 := 0;
      Category : Item_Category := Tab_Misc;
      Rarity : Rarity_Kind := Rarity_Common;
      Name_Hash : U32 := 0;
      Quantity : Natural range 0 .. Max_Potion_Stack := 0;
      Occupied : Boolean := False;
   end record;

   type Hero_Slot is range 1 .. Max_Players;
   type Loadout_Slot is range 1 .. Max_Loadouts;

   type Build_Stats is record
      Str, Dex, Int, Con, Skill_Pts, Free_Stat_Pts, Free_Skill_Pts : Natural := 0;
      Weapon_Id, Armor_Id : U32 := 0;
   end record;

   type Quest_Status is (Quest_Inactive, Quest_Active, Quest_Completed, Quest_Failed);

   type Quest_Entry is record
      Quest_Id : U32 := 0;
      Status : Quest_Status := Quest_Inactive;
      Keyword_Hash : U32 := 0;
      Pinned, Active : Boolean := False;
   end record;

   type Quest_Id_List is array (1 .. Max_Quests) of U32;

   type Minimap_Pin is record
      Quest_Id, Map_Id : U32 := 0;
      Tile_X, Tile_Y : Natural := 0;
      Visible, Active : Boolean := False;
   end record;

   subtype Note_Label is String (1 .. 32);

   type Map_Note is record
      Note_Id, Map_Id : U32 := 0;
      Tile_X, Tile_Y : Natural := 0;
      Icon_Id : U32 := 0;
      Label : Note_Label := [others => ' '];
      Active : Boolean := False;
   end record;

   procedure Reset;
   procedure Set_QoL_Flags (Flags : QoL_Flags);
   function Get_QoL_Flags return QoL_Flags;
   procedure Should_Auto_Pickup
     (Is_Gold : Boolean; Category : Item_Category; Pickup : out Boolean);

   procedure Add_Item (Hero : Hero_Slot; Item : Inventory_Item; Status : out I32);
   procedure Get_Inventory_Item
     (Hero : Hero_Slot; Slot : Positive; Item : out Inventory_Item; Status : out I32);
   procedure Count_By_Category
     (Hero : Hero_Slot; Category : Item_Category; Slot_Count, Total_Qty : out Natural);
   procedure Auto_Sort_Inventory (Hero : Hero_Slot);
   --  Deterministic capacity-accounting helper for the C ABI batch-loot probe:
   --  fills Hero's bag with synthetic common-potion token stacks (Item_Id =
   --  16#4C4F4F54#) up to Max_Potion_Stack per slot and reports Looted vs
   --  Remaining.  Source-object ownership/consumption lives outside this model;
   --  slot-preserving item moves use the stash transfer procedures below.
   procedure Loot_All_Batch
     (Hero : Hero_Slot; Item_Count : Natural;
      Looted, Remaining : out Natural; Status : out I32);

   procedure Send_To_Pyramid_Stash
     (Hero : Hero_Slot; Slot, Qty : Positive; Status : out I32);
   procedure Withdraw_From_Pyramid_Stash
     (Hero : Hero_Slot; Stash_Slot, Qty : Positive; Status : out I32);
   procedure Deposit_To_Shared_Stash
     (Hero : Hero_Slot; Slot, Qty : Positive; Status : out I32);
   procedure Withdraw_From_Shared_Stash
     (Hero : Hero_Slot; Stash_Slot, Qty : Positive; Status : out I32);
   procedure Get_Pyramid_Item (Slot : Positive; Item : out Inventory_Item; Status : out I32);
   procedure Get_Shared_Item (Slot : Positive; Item : out Inventory_Item; Status : out I32);

   procedure Set_Hero_Build (Hero : Hero_Slot; Stats : Build_Stats; Status : out I32);
   procedure Get_Hero_Build (Hero : Hero_Slot; Stats : out Build_Stats);
   procedure Respec_At_Shrine (Hero : Hero_Slot; Status : out I32);
   procedure Save_Loadout (Hero : Hero_Slot; Slot : Loadout_Slot; Status : out I32);
   procedure Apply_Loadout (Hero : Hero_Slot; Slot : Loadout_Slot; Status : out I32);

   procedure Upsert_Quest (Entry_Data : Quest_Entry; Status : out I32);
   procedure Filter_Quests
     (Use_Status : Boolean; Wanted_Status : Quest_Status; Keyword_Hash : U32;
      Matches : out Quest_Id_List; Match_Count : out Natural);
   procedure Set_Quest_Pin
     (Quest_Id, Map_Id : U32; Tile_X, Tile_Y : Natural; Visible : Boolean; Status : out I32);
   procedure Toggle_Quest_Pin (Quest_Id : U32; Visible : out Boolean; Status : out I32);
   procedure Get_Quest_Pin (Quest_Id : U32; Pin : out Minimap_Pin; Status : out I32);
   procedure Remove_Quest_Pin (Quest_Id : U32; Status : out I32);

   procedure Add_Map_Note (Note : Map_Note; Status : out I32);
   procedure Update_Map_Note (Note : Map_Note; Status : out I32);
   procedure Delete_Map_Note (Note_Id : U32; Status : out I32);
   procedure Get_Map_Note (Note_Id : U32; Note : out Map_Note; Status : out I32);
   function Get_Map_Note_Count return Natural;

   procedure Compute_Digest (Digest : out SHA256_Digest);
end Divinity.QoL;
