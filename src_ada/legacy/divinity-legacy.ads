package Divinity.Legacy with Preelaborate is
   Legacy_Magic : constant U32 := 16#444C_4547#;
   Receipt_Magic : constant U32 := 16#444C_5243#;
   Schema_V1 : constant U32 := 1;
   Schema_V2 : constant U32 := 2;
   V1_Wire_Size : constant := 96;
   V2_Wire_Size : constant := 128;
   Max_Wire_Size : constant := V2_Wire_Size;
   Max_Legacy_Items : constant := 3;
   Max_Hero_Name_Bytes : constant := 16;
   Max_Starter_Books : constant := 3;
   Max_Receipts : constant := 64;
   Receipt_Wire_Size : constant := 4 + 4 + (Max_Receipts * 16) + 32;
   Mode_Heirloom_Vault : constant U32 := 1;
   Mode_Heritage_Chronicle : constant U32 := 2;
   Mode_Ascended_NG_Plus : constant U32 := 3;
   Archetype_Warrior : constant U32 := 0;
   Archetype_Survivor : constant U32 := 1;
   Archetype_Mage : constant U32 := 2;
   Valid_Skill_Mask : constant U32 := 16#0000_FFFF#;
   Max_Heirloom_Gold : constant U32 := 5_000;
   Max_Chronicle_Gold : constant U32 := 1_000;
   Max_NG_Plus_Gold : constant U32 := 50_000;
   Max_Act1_Awaken_Level : constant U32 := 5;
   Max_Stat_Value : constant U32 := 1_000;
   Max_Level_Value : constant U32 := 99;
   Max_Native_Item_Id : constant U32 := 16#07FF#;
   Min_Legacy_Sub_Item_Id : constant U32 := 16#0800#;
   Max_Legacy_Sub_Item_Id : constant U32 := 16#0FFF#;
   Flag_Migrated_From_V1 : constant U32 := 16#0001#;
   Flag_Opt_In_NG_Plus : constant U32 := 16#0002#;
   Valid_Flags_Mask : constant U32 := 16#0003#;

   type Legacy_Item_Array_Type is array (Natural range <>) of U32;
   subtype Legacy_Item_Array is
     Legacy_Item_Array_Type (0 .. Max_Legacy_Items - 1);
   subtype Hero_Name_Bytes is Byte_Array (0 .. Max_Hero_Name_Bytes - 1);
   subtype V1_Buffer is Byte_Array (0 .. V1_Wire_Size - 1);
   subtype V2_Buffer is Byte_Array (0 .. V2_Wire_Size - 1);
   subtype Receipt_Buffer is Byte_Array (0 .. Receipt_Wire_Size - 1);

   type Item_Sub_Kind is
     (Sub_Empty, Sub_Keep, Sub_Replaced_Legacy, Sub_Rejected_Unknown);
   type Item_Sub_Entry is record
      Source_Id, Target_Id : U32;
      Kind : Item_Sub_Kind;
   end record;
   type Item_Sub_Array is array (0 .. Max_Legacy_Items - 1) of Item_Sub_Entry;
   type Starter_Book_Array is array (0 .. Max_Starter_Books - 1) of U32;

   type Legacy_V2_Record is record
      Magic, Schema_Version, Mode, Source_Build : U32;
      Import_Id : U64;
      Hero_Archetype, Gold_Share : U32;
      Item_Ids : Legacy_Item_Array;
      Skill_Mask : U32;
      Hero_Name : Hero_Name_Bytes;
      Hero_Level, Base_Str, Base_Dex, Base_Int, Base_Con : U32;
      Chronicle_Flags, Flags, Reserved : U32;
      Digest : SHA256_Digest;
   end record;

   type Carryover_Outcome is record
      Mode, Hero_Archetype, Effective_Level : U32;
      Eff_Str, Eff_Dex, Eff_Int, Eff_Con : U32;
      Awarded_Gold, Passive_Trait_Id, Chronicle_Recap_Mask : U32;
      Starter_Books : Starter_Book_Array;
      Starter_Book_Count : Natural range 0 .. Max_Starter_Books;
      Enemy_Upscale_Pct : U32;
      Substituted_Count : Natural range 0 .. Max_Legacy_Items;
      Items : Item_Sub_Array;
      Migrated_From_V1 : Boolean;
   end record;

   procedure Reset;
   procedure Compute_Payload_SHA256
     (Bytes : Byte_Array; Digest : out SHA256_Digest);
   procedure Serialize_V1
     (Rec : Legacy_V2_Record; Buffer : out V1_Buffer; Status : out I32);
   procedure Serialize_V2
     (Rec : Legacy_V2_Record; Buffer : out V2_Buffer; Status : out I32);
   procedure Deserialize_And_Migrate
     (Buffer : Byte_Array; Rec : out Legacy_V2_Record; Migrated : out Boolean;
      Status : out I32);
   procedure Validate_Record (Rec : Legacy_V2_Record; Status : out I32);
   procedure Preview_Item_Substitutions
     (Item_Ids : Legacy_Item_Array; Preview : out Item_Sub_Array;
      Substituted_Count, Rejected_Count : out Natural; Status : out I32);
   procedure Redeem_Legacy_Record
     (Rec : Legacy_V2_Record; Outcome : out Carryover_Outcome;
      Status : out I32);
   function Has_Import_Receipt (Import_Id : U64) return Boolean;
   function Receipt_Count return Natural;
   procedure Serialize_Receipts (Buffer : out Receipt_Buffer; Status : out I32);
   procedure Restore_Receipts (Buffer : Byte_Array; Status : out I32);
   procedure Compute_Digest (Digest : out SHA256_Digest);
end Divinity.Legacy;
