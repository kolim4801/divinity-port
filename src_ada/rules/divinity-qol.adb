with Interfaces; use Interfaces;

package body Divinity.QoL is
   type Slots is array (Positive range <>) of Inventory_Item;
   type Inventories is array (Hero_Slot) of Slots (1 .. Max_Inventory_Slots);
   type Builds is array (Hero_Slot) of Build_Stats;
   type Preset is record
      Stats : Build_Stats;
      Valid : Boolean := False;
   end record;
   type Presets is array (Hero_Slot, Loadout_Slot) of Preset;
   type Quest_Array is array (1 .. Max_Quests) of Quest_Entry;
   type Pin_Array is array (1 .. Max_Map_Pins) of Minimap_Pin;
   type Note_Array is array (1 .. Max_Map_Notes) of Map_Note;
   type Arena is record
      Flags : QoL_Flags;
      Bags : Inventories;
      Pyramid, Shared : Slots (1 .. Max_Stash_Slots);
      Heroes : Builds;
      Loadouts : Presets;
      Quests : Quest_Array;
      Pins : Pin_Array;
      Notes : Note_Array;
   end record;

   Empty : constant Arena :=
     (Notes => [others => (Label => [others => ' '], others => <>)], others => <>);
   State : Arena :=
     (Notes => [others => (Label => [others => ' '], others => <>)], others => <>);

   procedure Reset is
   begin
      State := Empty;
   end Reset;

   procedure Set_QoL_Flags (Flags : QoL_Flags) is
   begin
      State.Flags := Flags;
   end Set_QoL_Flags;

   function Get_QoL_Flags return QoL_Flags is (State.Flags);

   procedure Should_Auto_Pickup
     (Is_Gold : Boolean; Category : Item_Category; Pickup : out Boolean)
   is
   begin
      Pickup := (if Is_Gold then State.Flags.Auto_Pickup_Gold
                 else Category = Tab_Potion and then State.Flags.Auto_Pickup_Potions);
   end Should_Auto_Pickup;

   procedure Insert (Dest : in out Slots; Item : Inventory_Item; Status : out I32) is
      Free : Natural := 0;
      Capacity : Natural := 0;
      Remaining : Natural := Item.Quantity;

      function Matches (Current : Inventory_Item) return Boolean is
        (Current.Occupied and then Current.Category = Tab_Potion
         and then Current.Item_Id = Item.Item_Id
         and then Current.Category = Item.Category
         and then Current.Rarity = Item.Rarity
         and then Current.Name_Hash = Item.Name_Hash);
   begin
      if Item.Item_Id = 0 or else Remaining = 0 then
         Status := Div_Err_Invalid;
         return;
      end if;

      --  One empty slot always fits the entire input, even before merging.
      for I in Dest'Range loop
         if not Dest (I).Occupied then
            Free := I;
            exit;
         elsif Item.Category = Tab_Potion and then Matches (Dest (I)) then
            Capacity := Capacity + Max_Potion_Stack - Dest (I).Quantity;
         end if;
      end loop;
      if Free = 0 and then Capacity < Remaining then
         Status := Div_Err_Bounds;
         return;
      end if;

      Status := Div_Ok;
      if Item.Category = Tab_Potion then
         for Current of Dest loop
            if Matches (Current) then
               declare
                  Qty : constant Natural :=
                    Natural'Min (Remaining, Max_Potion_Stack - Current.Quantity);
               begin
                  Current.Quantity := Current.Quantity + Qty;
                  Remaining := Remaining - Qty;
                  if Remaining = 0 then
                     return;
                  end if;
               end;
            end if;
         end loop;
      end if;
      Dest (Free) := Item;
      Dest (Free).Quantity := Remaining;
      Dest (Free).Occupied := True;
   end Insert;

   procedure Add_Item (Hero : Hero_Slot; Item : Inventory_Item; Status : out I32) is
   begin
      Insert (State.Bags (Hero), Item, Status);
   end Add_Item;

   procedure Read_Slot
     (Source : Slots; Slot : Positive; Item : out Inventory_Item; Status : out I32)
   is
   begin
      if Slot not in Source'Range then
         Item := (others => <>);
         Status := Div_Err_Bounds;
      else
         Item := Source (Slot);
         Status := Div_Ok;
      end if;
   end Read_Slot;

   procedure Get_Inventory_Item
     (Hero : Hero_Slot; Slot : Positive; Item : out Inventory_Item; Status : out I32)
   is
   begin
      Read_Slot (State.Bags (Hero), Slot, Item, Status);
   end Get_Inventory_Item;

   procedure Count_By_Category
     (Hero : Hero_Slot; Category : Item_Category; Slot_Count, Total_Qty : out Natural)
   is
   begin
      Slot_Count := 0;
      Total_Qty := 0;
      for Item of State.Bags (Hero) loop
         if Item.Occupied and then Item.Category = Category then
            Slot_Count := Slot_Count + 1;
            Total_Qty := Total_Qty + Item.Quantity;
         end if;
      end loop;
   end Count_By_Category;

   procedure Auto_Sort_Inventory (Hero : Hero_Slot) is
      Bag : Slots renames State.Bags (Hero);
      function Before (L, R : Inventory_Item) return Boolean is
        (if L.Occupied /= R.Occupied then L.Occupied
         elsif L.Category /= R.Category then L.Category < R.Category
         elsif L.Rarity /= R.Rarity then L.Rarity > R.Rarity
         elsif L.Item_Id /= R.Item_Id then L.Item_Id < R.Item_Id
         elsif L.Name_Hash /= R.Name_Hash then L.Name_Hash < R.Name_Hash
         else L.Quantity > R.Quantity);
   begin
      for I in 2 .. Bag'Last loop
         declare
            Item : constant Inventory_Item := Bag (I);
            J : Positive := I;
         begin
            while J > 1 and then Before (Item, Bag (J - 1)) loop
               Bag (J) := Bag (J - 1);
               J := J - 1;
            end loop;
            Bag (J) := Item;
         end;
      end loop;
   end Auto_Sort_Inventory;

   --  Deterministic capacity-accounting helper for the C ABI batch-loot probe:
   --  fills Hero's bag with synthetic common-potion token stacks (Item_Id =
   --  16#4C4F4F54#) up to Max_Potion_Stack per slot and reports Looted vs
   --  Remaining.  Source-object ownership/consumption lives outside this model;
   --  slot-preserving item moves use the stash transfer procedures below.
   procedure Loot_All_Batch
     (Hero : Hero_Slot; Item_Count : Natural;
      Looted, Remaining : out Natural; Status : out I32)
   is
      Batch_Loot_Id : constant U32 := 16#4C4F4F54#;
   begin
      Looted := 0;
      Remaining := Item_Count;
      if not State.Flags.Loot_All_Enabled then
         Status := Div_Err_Unsupported;
         return;
      end if;
      if Item_Count = 0 then
         Status := Div_Ok;
         return;
      end if;

      for Item of State.Bags (Hero) loop
         if Item.Occupied and then Item.Category = Tab_Potion
           and then Item.Item_Id = Batch_Loot_Id
           and then Item.Rarity = Rarity_Common and then Item.Name_Hash = Batch_Loot_Id
           and then Item.Quantity < Max_Potion_Stack
         then
            declare
               Qty : constant Natural :=
                 Natural'Min (Remaining, Max_Potion_Stack - Item.Quantity);
            begin
               Item.Quantity := Item.Quantity + Qty;
               Remaining := Remaining - Qty;
            end;
            exit when Remaining = 0;
         end if;
      end loop;

      for Item of State.Bags (Hero) loop
         exit when Remaining = 0;
         if not Item.Occupied then
            declare
               Qty : constant Natural := Natural'Min (Remaining, Max_Potion_Stack);
            begin
               Item := (Item_Id => Batch_Loot_Id, Category => Tab_Potion,
                        Rarity => Rarity_Common, Name_Hash => Batch_Loot_Id,
                        Quantity => Qty, Occupied => True);
               Remaining := Remaining - Qty;
            end;
         end if;
      end loop;
      Looted := Item_Count - Remaining;
      Status := Div_Ok;
   end Loot_All_Batch;

   procedure Transfer_Item
     (Source, Dest : in out Slots; Slot, Qty : Positive; Status : out I32)
   is
      Item : Inventory_Item;
   begin
      Read_Slot (Source, Slot, Item, Status);
      if Status /= Div_Ok then
         return;
      elsif not Item.Occupied then
         Status := Div_Err_Invalid;
      elsif Qty > Item.Quantity then
         Status := Div_Err_Bounds;
      else
         Item.Quantity := Qty;
         Insert (Dest, Item, Status);
         if Status = Div_Ok then
            Source (Slot).Quantity := Source (Slot).Quantity - Qty;
            if Source (Slot).Quantity = 0 then
               Source (Slot) := (others => <>);
            end if;
         end if;
      end if;
   end Transfer_Item;

   procedure Send_To_Pyramid_Stash
     (Hero : Hero_Slot; Slot, Qty : Positive; Status : out I32)
   is
   begin
      Transfer_Item (State.Bags (Hero), State.Pyramid, Slot, Qty, Status);
   end Send_To_Pyramid_Stash;

   procedure Withdraw_From_Pyramid_Stash
     (Hero : Hero_Slot; Stash_Slot, Qty : Positive; Status : out I32)
   is
   begin
      Transfer_Item (State.Pyramid, State.Bags (Hero), Stash_Slot, Qty, Status);
   end Withdraw_From_Pyramid_Stash;

   procedure Get_Pyramid_Item (Slot : Positive; Item : out Inventory_Item; Status : out I32) is
   begin
      Read_Slot (State.Pyramid, Slot, Item, Status);
   end Get_Pyramid_Item;

   procedure Deposit_To_Shared_Stash
     (Hero : Hero_Slot; Slot, Qty : Positive; Status : out I32)
   is
   begin
      Transfer_Item (State.Bags (Hero), State.Shared, Slot, Qty, Status);
   end Deposit_To_Shared_Stash;

   procedure Withdraw_From_Shared_Stash
     (Hero : Hero_Slot; Stash_Slot, Qty : Positive; Status : out I32)
   is
   begin
      Transfer_Item (State.Shared, State.Bags (Hero), Stash_Slot, Qty, Status);
   end Withdraw_From_Shared_Stash;

   procedure Get_Shared_Item (Slot : Positive; Item : out Inventory_Item; Status : out I32) is
   begin
      Read_Slot (State.Shared, Slot, Item, Status);
   end Get_Shared_Item;

   function Stat_Total (B : Build_Stats) return I64 is
     (I64 (B.Str) + I64 (B.Dex) + I64 (B.Int) + I64 (B.Con) + I64 (B.Free_Stat_Pts));

   function Skill_Total (B : Build_Stats) return I64 is
     (I64 (B.Skill_Pts) + I64 (B.Free_Skill_Pts));

   procedure Set_Hero_Build (Hero : Hero_Slot; Stats : Build_Stats; Status : out I32) is
   begin
      State.Heroes (Hero) := Stats;
      Status := Div_Ok;
   end Set_Hero_Build;

   procedure Get_Hero_Build (Hero : Hero_Slot; Stats : out Build_Stats) is
   begin
      Stats := State.Heroes (Hero);
   end Get_Hero_Build;

   procedure Respec_At_Shrine (Hero : Hero_Slot; Status : out I32) is
      B : Build_Stats renames State.Heroes (Hero);
      Stats : constant I64 := Stat_Total (B);
      Skills : constant I64 := Skill_Total (B);
   begin
      if Stats > I64 (Natural'Last) or else Skills > I64 (Natural'Last) then
         Status := Div_Err_Bounds;
         return;
      end if;
      B := (Free_Stat_Pts => Natural (Stats), Free_Skill_Pts => Natural (Skills),
            Weapon_Id => B.Weapon_Id, Armor_Id => B.Armor_Id, others => <>);
      Status := Div_Ok;
   end Respec_At_Shrine;

   procedure Save_Loadout (Hero : Hero_Slot; Slot : Loadout_Slot; Status : out I32) is
   begin
      State.Loadouts (Hero, Slot) := (State.Heroes (Hero), True);
      Status := Div_Ok;
   end Save_Loadout;

   procedure Apply_Loadout (Hero : Hero_Slot; Slot : Loadout_Slot; Status : out I32) is
      Saved : Preset renames State.Loadouts (Hero, Slot);
      Current : Build_Stats renames State.Heroes (Hero);
   begin
      if not Saved.Valid or else Stat_Total (Saved.Stats) /= Stat_Total (Current)
        or else Skill_Total (Saved.Stats) /= Skill_Total (Current)
      then
         Status := Div_Err_Invalid;
         return;
      end if;
      Current := Saved.Stats;
      Status := Div_Ok;
   end Apply_Loadout;

   procedure Upsert_Quest (Entry_Data : Quest_Entry; Status : out I32) is
      Slot : Natural := 0;
   begin
      if Entry_Data.Quest_Id = 0 then
         Status := Div_Err_Invalid;
         return;
      end if;
      for I in State.Quests'Range loop
         if State.Quests (I).Active
           and then State.Quests (I).Quest_Id = Entry_Data.Quest_Id
         then
            Slot := I;
            exit;
         elsif Slot = 0 and then not State.Quests (I).Active then
            Slot := I;
         end if;
      end loop;
      if not Entry_Data.Active then
         if Slot /= 0 and then State.Quests (Slot).Active then
            State.Quests (Slot) := (others => <>);
         end if;
         Status := Div_Ok;
      elsif Slot = 0 then
         Status := Div_Err_Bounds;
      else
         State.Quests (Slot) := Entry_Data;
         Status := Div_Ok;
      end if;
   end Upsert_Quest;

   procedure Filter_Quests
     (Use_Status : Boolean; Wanted_Status : Quest_Status; Keyword_Hash : U32;
      Matches : out Quest_Id_List; Match_Count : out Natural)
   is
      J : Natural;
   begin
      Matches := [others => 0];
      Match_Count := 0;
      for Q of State.Quests loop
         if Q.Active and then (not Use_Status or else Q.Status = Wanted_Status)
           and then (Keyword_Hash = 0 or else Q.Keyword_Hash = Keyword_Hash)
         then
            Match_Count := Match_Count + 1;
            J := Match_Count;
            while J > 1 and then Matches (J - 1) > Q.Quest_Id loop
               Matches (J) := Matches (J - 1);
               J := J - 1;
            end loop;
            Matches (J) := Q.Quest_Id;
         end if;
      end loop;
   end Filter_Quests;

   function Find_Pin (Quest_Id : U32; Allocate : Boolean := False) return Natural is
      Free : Natural := 0;
   begin
      for I in State.Pins'Range loop
         if State.Pins (I).Active then
            if State.Pins (I).Quest_Id = Quest_Id then
               return I;
            end if;
         elsif Allocate and then Free = 0 then
            Free := I;
         end if;
      end loop;
      return Free;
   end Find_Pin;

   procedure Set_Quest_Pin
     (Quest_Id, Map_Id : U32; Tile_X, Tile_Y : Natural; Visible : Boolean; Status : out I32)
   is
      Slot : constant Natural := Find_Pin (Quest_Id, True);
   begin
      if Quest_Id = 0 then
         Status := Div_Err_Invalid;
      elsif Slot = 0 then
         Status := Div_Err_Bounds;
      else
         State.Pins (Slot) := (Quest_Id, Map_Id, Tile_X, Tile_Y, Visible, True);
         Status := Div_Ok;
      end if;
   end Set_Quest_Pin;

   procedure Toggle_Quest_Pin (Quest_Id : U32; Visible : out Boolean; Status : out I32) is
      Slot : constant Natural := Find_Pin (Quest_Id);
   begin
      if Slot = 0 then
         Visible := False;
         Status := Div_Err_Invalid;
      else
         Visible := not State.Pins (Slot).Visible;
         State.Pins (Slot).Visible := Visible;
         Status := Div_Ok;
      end if;
   end Toggle_Quest_Pin;

   procedure Get_Quest_Pin (Quest_Id : U32; Pin : out Minimap_Pin; Status : out I32) is
      Slot : constant Natural := Find_Pin (Quest_Id);
   begin
      if Slot = 0 then
         Pin := (others => <>);
         Status := Div_Err_Invalid;
      else
         Pin := State.Pins (Slot);
         Status := Div_Ok;
      end if;
   end Get_Quest_Pin;

   procedure Remove_Quest_Pin (Quest_Id : U32; Status : out I32) is
      Slot : constant Natural := Find_Pin (Quest_Id);
   begin
      if Slot = 0 then
         Status := Div_Err_Invalid;
      else
         State.Pins (Slot) := (others => <>);
         Status := Div_Ok;
      end if;
   end Remove_Quest_Pin;

   function Find_Note (Note_Id : U32) return Natural is
   begin
      for I in State.Notes'Range loop
         if State.Notes (I).Active and then State.Notes (I).Note_Id = Note_Id then
            return I;
         end if;
      end loop;
      return 0;
   end Find_Note;

   procedure Add_Map_Note (Note : Map_Note; Status : out I32) is
   begin
      if Note.Note_Id = 0 then
         Status := Div_Err_Invalid;
      elsif Find_Note (Note.Note_Id) /= 0 then
         Status := Div_Err_Duplicate;
      else
         for N of State.Notes loop
            if not N.Active then
               N := Note;
               N.Active := True;
               Status := Div_Ok;
               return;
            end if;
         end loop;
         Status := Div_Err_Bounds;
      end if;
   end Add_Map_Note;

   procedure Update_Map_Note (Note : Map_Note; Status : out I32) is
      Slot : constant Natural := Find_Note (Note.Note_Id);
   begin
      if Slot = 0 then
         Status := Div_Err_Invalid;
      else
         State.Notes (Slot) := Note;
         State.Notes (Slot).Active := True;
         Status := Div_Ok;
      end if;
   end Update_Map_Note;

   procedure Delete_Map_Note (Note_Id : U32; Status : out I32) is
      Slot : constant Natural := Find_Note (Note_Id);
   begin
      if Slot = 0 then
         Status := Div_Err_Invalid;
      else
         State.Notes (Slot) := (others => <>);
         Status := Div_Ok;
      end if;
   end Delete_Map_Note;

   procedure Get_Map_Note (Note_Id : U32; Note : out Map_Note; Status : out I32) is
      Slot : constant Natural := Find_Note (Note_Id);
   begin
      if Slot = 0 then
         Note := (others => <>);
         Status := Div_Err_Invalid;
      else
         Note := State.Notes (Slot);
         Status := Div_Ok;
      end if;
   end Get_Map_Note;

   function Get_Map_Note_Count return Natural is
      Count : Natural := 0;
   begin
      for N of State.Notes loop
         if N.Active then
            Count := Count + 1;
         end if;
      end loop;
      return Count;
   end Get_Map_Note_Count;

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
      procedure Put (Word : U32) is
      begin
         Ctx.Words (Ctx.Used) := Word;
         Ctx.Bits := Ctx.Bits + 32;
         if Ctx.Used = 15 then
            Compress (Ctx); Ctx.Used := 0;
         else
            Ctx.Used := Ctx.Used + 1;
         end if;
      end Put;
      procedure Put_64 (Value : U64) is
      begin
         Put (U32 (Shift_Right (Value, 32))); Put (U32'Mod (Value));
      end Put_64;

      procedure Put_Slots (Items : Slots) is
      begin
         for Item of Items loop
            Put (Item.Item_Id);
            Put (Item_Category'Pos (Item.Category));
            Put (Rarity_Kind'Pos (Item.Rarity));
            Put (Item.Name_Hash);
            Put (U32 (Item.Quantity));
            Put (Boolean'Pos (Item.Occupied));
         end loop;
      end Put_Slots;

      procedure Put_Build (B : Build_Stats) is
      begin
         Put (U32 (B.Str));
         Put (U32 (B.Dex));
         Put (U32 (B.Int));
         Put (U32 (B.Con));
         Put (U32 (B.Skill_Pts));
         Put (U32 (B.Free_Stat_Pts));
         Put (U32 (B.Free_Skill_Pts));
         Put (B.Weapon_Id);
         Put (B.Armor_Id);
      end Put_Build;

      Packed : U32;
   begin
      Put (16#514F4C31#);  --  QOL1
      Put (Boolean'Pos (State.Flags.Loot_Highlight));
      Put (Boolean'Pos (State.Flags.Auto_Pickup_Gold));
      Put (Boolean'Pos (State.Flags.Auto_Pickup_Potions));
      Put (Boolean'Pos (State.Flags.Esc_Closes_Windows));
      Put (Boolean'Pos (State.Flags.Loot_All_Enabled));
      Put (U32 (State.Flags.Camera_Pan_Speed_Pct));
      for Bag of State.Bags loop
         Put_Slots (Bag);
      end loop;
      Put_Slots (State.Pyramid);
      Put_Slots (State.Shared);
      for B of State.Heroes loop
         Put_Build (B);
      end loop;
      for Saved of State.Loadouts loop
         Put_Build (Saved.Stats);
         Put (Boolean'Pos (Saved.Valid));
      end loop;
      for Q of State.Quests loop
         Put (Q.Quest_Id);
         Put (Quest_Status'Pos (Q.Status));
         Put (Q.Keyword_Hash);
         Put (Boolean'Pos (Q.Pinned));
         Put (Boolean'Pos (Q.Active));
      end loop;
      for P of State.Pins loop
         Put (P.Quest_Id);
         Put (P.Map_Id);
         Put (U32 (P.Tile_X));
         Put (U32 (P.Tile_Y));
         Put (Boolean'Pos (P.Visible));
         Put (Boolean'Pos (P.Active));
      end loop;
      for N of State.Notes loop
         Put (N.Note_Id);
         Put (N.Map_Id);
         Put (U32 (N.Tile_X));
         Put (U32 (N.Tile_Y));
         Put (N.Icon_Id);
         Packed := 0;
         for I in N.Label'Range loop
            Packed := Shift_Left (Packed, 8) or Character'Pos (N.Label (I));
            if I mod 4 = 0 then
               Put (Packed);
            end if;
         end loop;
         Put (Boolean'Pos (N.Active));
      end loop;
      Message_Bits := Ctx.Bits;
      Put (16#80000000#);
      while Ctx.Used /= 14 loop Put (0); end loop;
      Put_64 (Message_Bits);
      for Word of Ctx.Hash loop
         for I in reverse 0 .. 3 loop
            Digest.Bytes (Cursor) := U8'Mod (Shift_Right (Word, I * 8));
            Cursor := Cursor + 1;
         end loop;
      end loop;
   end Compute_Digest;
end Divinity.QoL;
