with Interfaces; use Interfaces;

package body Divinity.Legacy is
   type Receipt is record
      Import_Id : U64;
      Mode, Flags : U32;
   end record;
   type Receipt_Table is array (0 .. Max_Receipts - 1) of Receipt;
   type Receipt_State is record
      Count : Natural range 0 .. Max_Receipts := 0;
      Entries : Receipt_Table := [others => (0, 0, 0)];
   end record;
   State : Receipt_State := (Count => 0, Entries => [others => (0, 0, 0)]);

   procedure Reset is
   begin
      State := (others => <>);
   end Reset;

   procedure Write_U32 (Buffer : in out Byte_Array; Offset : Natural;
                        Value : U32) is
   begin
      for I in 0 .. 3 loop
         Buffer (Buffer'First + Offset + I) :=
           U8'Mod (Shift_Right (Value, (3 - I) * 8));
      end loop;
   end Write_U32;

   procedure Write_U64 (Buffer : in out Byte_Array; Offset : Natural;
                        Value : U64) is
   begin
      Write_U32 (Buffer, Offset, U32 (Shift_Right (Value, 32)));
      Write_U32 (Buffer, Offset + 4, U32'Mod (Value));
   end Write_U64;

   function Read_U32 (Buffer : Byte_Array; Offset : Natural) return U32 is
      Value : U32 := 0;
   begin
      for I in 0 .. 3 loop
         Value := Shift_Left (Value, 8) or U32 (Buffer (Buffer'First + Offset + I));
      end loop;
      return Value;
   end Read_U32;

   function Read_U64 (Buffer : Byte_Array; Offset : Natural) return U64 is
     (Shift_Left (U64 (Read_U32 (Buffer, Offset)), 32)
      or U64 (Read_U32 (Buffer, Offset + 4)));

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
      Used : Natural range 0 .. 63 := 0;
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

   procedure Put_Byte (Ctx : in out Hash_Ctx; Value : U8) is
      Word : U32 renames Ctx.Words (Ctx.Used / 4);
   begin
      if Ctx.Used mod 4 = 0 then
         Word := U32 (Value);
      else
         Word := Shift_Left (Word, 8) or U32 (Value);
      end if;
      Ctx.Bits := Ctx.Bits + 8;
      if Ctx.Used = 63 then
         Compress (Ctx);
         Ctx.Used := 0;
      else
         Ctx.Used := Ctx.Used + 1;
      end if;
   end Put_Byte;

   procedure Put_Bytes (Ctx : in out Hash_Ctx; Bytes : Byte_Array) is
   begin
      for Value of Bytes loop
         Put_Byte (Ctx, Value);
      end loop;
   end Put_Bytes;

   procedure Put_U32_BE (Ctx : in out Hash_Ctx; Value : U32) is
   begin
      for I in reverse 0 .. 3 loop
         Put_Byte (Ctx, U8'Mod (Shift_Right (Value, I * 8)));
      end loop;
   end Put_U32_BE;

   procedure Put_U64_BE (Ctx : in out Hash_Ctx; Value : U64) is
   begin
      Put_U32_BE (Ctx, U32 (Shift_Right (Value, 32)));
      Put_U32_BE (Ctx, U32'Mod (Value));
   end Put_U64_BE;

   procedure Finalize (Ctx : in out Hash_Ctx; Digest : out SHA256_Digest) is
      Message_Bits : constant U64 := Ctx.Bits;
   begin
      Put_Byte (Ctx, 16#80#);
      while Ctx.Used /= 56 loop
         Put_Byte (Ctx, 0);
      end loop;
      Put_U64_BE (Ctx, Message_Bits);
      for I in Hash_Index loop
         Write_U32 (Digest.Bytes, I * 4, Ctx.Hash (I));
      end loop;
   end Finalize;

   procedure Compute_Payload_SHA256
     (Bytes : Byte_Array; Digest : out SHA256_Digest)
   is
      Ctx : Hash_Ctx;
   begin
      Put_Bytes (Ctx, Bytes);
      Finalize (Ctx, Digest);
   end Compute_Payload_SHA256;

   procedure Seal (Buffer : in out Byte_Array) is
      Last : constant Natural := Buffer'Last - SHA_Bytes'Length;
      Digest : SHA256_Digest;
   begin
      Compute_Payload_SHA256 (Buffer (Buffer'First .. Last), Digest);
      Buffer (Last + 1 .. Buffer'Last) := Digest.Bytes;
   end Seal;

   function Checksum_Matches (Buffer : Byte_Array) return Boolean is
      Last : constant Natural := Buffer'Last - SHA_Bytes'Length;
      Digest : SHA256_Digest;
   begin
      Compute_Payload_SHA256 (Buffer (Buffer'First .. Last), Digest);
      return Buffer (Last + 1 .. Buffer'Last) = Digest.Bytes;
   end Checksum_Matches;

   procedure Encode (Rec : Legacy_V2_Record; Buffer : out Byte_Array) is
      V2 : constant Boolean := Buffer'Length = V2_Wire_Size;
   begin
      Buffer := [others => 0];
      Write_U32 (Buffer, 0, Rec.Magic);
      Write_U32 (Buffer, 4, (if V2 then Schema_V2 else Schema_V1));
      Write_U32 (Buffer, 8, Rec.Mode);
      Write_U32 (Buffer, 12, Rec.Source_Build);
      Write_U64 (Buffer, 16, Rec.Import_Id);
      Write_U32 (Buffer, 24, Rec.Hero_Archetype);
      Write_U32 (Buffer, 28, Rec.Gold_Share);
      for I in Rec.Item_Ids'Range loop
         Write_U32 (Buffer, 32 + 4 * I, Rec.Item_Ids (I));
      end loop;
      Write_U32 (Buffer, 44, Rec.Skill_Mask);
      Buffer (Buffer'First + 48 .. Buffer'First + 63) := Rec.Hero_Name;
      if V2 then
         Write_U32 (Buffer, 64, Rec.Hero_Level);
         Write_U32 (Buffer, 68, Rec.Base_Str);
         Write_U32 (Buffer, 72, Rec.Base_Dex);
         Write_U32 (Buffer, 76, Rec.Base_Int);
         Write_U32 (Buffer, 80, Rec.Base_Con);
         Write_U32 (Buffer, 84, Rec.Chronicle_Flags);
         Write_U32 (Buffer, 88, Rec.Flags);
         Write_U32 (Buffer, 92, Rec.Reserved);
      end if;
      Seal (Buffer);
   end Encode;

   procedure Serialize
     (Rec : Legacy_V2_Record; Buffer : out Byte_Array; Status : out I32) is
   begin
      if Rec.Magic /= Legacy_Magic
        or else Rec.Import_Id = 0
        or else Rec.Mode not in Mode_Heirloom_Vault .. Mode_Ascended_NG_Plus
      then
         Buffer := [others => 0];
         Status := Div_Err_Invalid;
      else
         Encode (Rec, Buffer);
         Status := Div_Ok;
      end if;
   end Serialize;

   procedure Serialize_V1
     (Rec : Legacy_V2_Record; Buffer : out V1_Buffer; Status : out I32)
   is
      Migrated : Legacy_V2_Record := Rec;
   begin
      if Rec.Mode = Mode_Ascended_NG_Plus then
         Buffer := [others => 0];
         Status := Div_Err_Unsupported;
         return;
      end if;
      Migrated.Schema_Version := Schema_V2;
      Migrated.Hero_Level := 1;
      Migrated.Flags := Flag_Migrated_From_V1;
      Migrated.Reserved := 0;
      Migrated.Base_Str := 10;
      Migrated.Base_Dex := 10;
      Migrated.Base_Int := 10;
      Migrated.Base_Con := 10;
      Validate_Record (Migrated, Status);
      if Status /= Div_Ok then
         Buffer := [others => 0];
         return;
      end if;
      Serialize (Rec, Buffer, Status);
   end Serialize_V1;

   procedure Serialize_V2
     (Rec : Legacy_V2_Record; Buffer : out V2_Buffer; Status : out I32) is
   begin
      Validate_Record (Rec, Status);
      if Status /= Div_Ok then
         Buffer := [others => 0];
         return;
      end if;
      Encode (Rec, Buffer);
   end Serialize_V2;

   procedure Starter_Stats
     (Archetype, Bonus : U32; Str, Dex, Int, Con : out U32) is
   begin
      case Archetype is
         when Archetype_Warrior =>
            Str := 14 + 2 * Bonus;
            Dex := 10 + Bonus;
            Int := 8;
            Con := 12 + Bonus;
         when Archetype_Survivor =>
            Str := 10 + Bonus;
            Dex := 14 + 2 * Bonus;
            Int := 10 + Bonus;
            Con := 10 + Bonus;
         when Archetype_Mage =>
            Str := 8;
            Dex := 10 + Bonus;
            Int := 14 + 2 * Bonus;
            Con := 10 + Bonus;
         when others =>
            Str := 0;
            Dex := 0;
            Int := 0;
            Con := 0;
      end case;
   end Starter_Stats;

   procedure Deserialize_And_Migrate
     (Buffer : Byte_Array; Rec : out Legacy_V2_Record; Migrated : out Boolean;
      Status : out I32)
   is
      First : constant Natural := Buffer'First;
      Version : U32;
      Canonical : V2_Buffer;
   begin
      Migrated := False;
      Rec := (Import_Id => 0, Item_Ids => [others => 0],
              Hero_Name => [others => 0], Digest => (Bytes => [others => 0]),
              others => 0);
      if Buffer'Length not in V1_Wire_Size | V2_Wire_Size then
         Status := Div_Err_Bounds;
         return;
      elsif Read_U32 (Buffer, 0) /= Legacy_Magic then
         Status := Div_Err_Invalid;
         return;
      end if;
      Version := Read_U32 (Buffer, 4);
      if Version not in Schema_V1 | Schema_V2 then
         Status := Div_Err_Version;
         return;
      elsif (Version = Schema_V1) /= (Buffer'Length = V1_Wire_Size) then
         Status := Div_Err_Bounds;
         return;
      elsif not Checksum_Matches (Buffer) then
         Status := Div_Err_Checksum;
         return;
      end if;

      Rec.Magic := Legacy_Magic;
      Rec.Schema_Version := Schema_V2;
      Rec.Mode := Read_U32 (Buffer, 8);
      Rec.Source_Build := Read_U32 (Buffer, 12);
      Rec.Import_Id := Read_U64 (Buffer, 16);
      Rec.Hero_Archetype := Read_U32 (Buffer, 24);
      Rec.Gold_Share := Read_U32 (Buffer, 28);
      for I in Rec.Item_Ids'Range loop
         Rec.Item_Ids (I) := Read_U32 (Buffer, 32 + 4 * I);
      end loop;
      Rec.Skill_Mask := Read_U32 (Buffer, 44);
      Rec.Hero_Name := Buffer (First + 48 .. First + 63);
      if Version = Schema_V1 then
         Rec.Hero_Level := 1;
         Starter_Stats (Rec.Hero_Archetype, 0, Rec.Base_Str, Rec.Base_Dex,
                        Rec.Base_Int, Rec.Base_Con);
         Rec.Chronicle_Flags := Rec.Skill_Mask and Valid_Skill_Mask;
         Rec.Flags := Flag_Migrated_From_V1;
         Rec.Reserved := 0;
         Encode (Rec, Canonical);
         Rec.Digest.Bytes := Canonical (96 .. 127);
         Migrated := True;
      else
         Rec.Hero_Level := Read_U32 (Buffer, 64);
         Rec.Base_Str := Read_U32 (Buffer, 68);
         Rec.Base_Dex := Read_U32 (Buffer, 72);
         Rec.Base_Int := Read_U32 (Buffer, 76);
         Rec.Base_Con := Read_U32 (Buffer, 80);
         Rec.Chronicle_Flags := Read_U32 (Buffer, 84);
         Rec.Flags := Read_U32 (Buffer, 88);
         Rec.Reserved := Read_U32 (Buffer, 92);
         Rec.Digest.Bytes := Buffer (First + 96 .. Buffer'Last);
      end if;
      Validate_Record (Rec, Status);
   end Deserialize_And_Migrate;

   procedure Preview_Item_Substitutions
     (Item_Ids : Legacy_Item_Array; Preview : out Item_Sub_Array;
      Substituted_Count, Rejected_Count : out Natural; Status : out I32)
   is
   begin
      Substituted_Count := 0;
      Rejected_Count := 0;
      for I in Item_Ids'Range loop
         declare
            Id : constant U32 := Item_Ids (I);
         begin
            case Id is
               when 0 =>
                  Preview (I) := (0, 0, Sub_Empty);
               when 1 .. Max_Native_Item_Id =>
                  Preview (I) := (Id, Id, Sub_Keep);
               when Min_Legacy_Sub_Item_Id .. Max_Legacy_Sub_Item_Id =>
                  Preview (I) :=
                    (Id, 16#0100# + Id mod 16#0020#, Sub_Replaced_Legacy);
                  Substituted_Count := Substituted_Count + 1;
               when others =>
                  Preview (I) := (Id, 0, Sub_Rejected_Unknown);
                  Rejected_Count := Rejected_Count + 1;
            end case;
         end;
      end loop;
      Status := Div_Ok;
   end Preview_Item_Substitutions;

   function Item_Count (Ids : Legacy_Item_Array) return Natural is
      Count : Natural := 0;
   begin
      for Id of Ids loop
         if Id /= 0 then
            Count := Count + 1;
         end if;
      end loop;
      return Count;
   end Item_Count;

   procedure Validate_Record (Rec : Legacy_V2_Record; Status : out I32) is
      Terminated : Boolean := False;
      Preview : Item_Sub_Array;
      Substituted, Rejected : Natural;
      Gold_Cap : U32;
   begin
      Status := Div_Err_Invalid;
      if Rec.Magic /= Legacy_Magic or else Rec.Schema_Version /= Schema_V2
        or else Rec.Import_Id = 0 or else Rec.Hero_Archetype > Archetype_Mage
        or else (Rec.Skill_Mask and not Valid_Skill_Mask) /= 0
        or else (Rec.Flags and not Valid_Flags_Mask) /= 0
        or else Rec.Reserved /= 0
      then
         return;
      end if;
      for Ch of Rec.Hero_Name loop
         if Ch = 0 then
            Terminated := True;
         elsif Terminated or else Ch not in 16#20# .. 16#7E# then
            return;
         end if;
      end loop;
      Preview_Item_Substitutions
        (Rec.Item_Ids, Preview, Substituted, Rejected, Status);
      if Rejected > 0 then
         Status := Div_Err_Unsupported;
         return;
      end if;

      Status := Div_Err_Invalid;
      case Rec.Mode is
         when Mode_Heirloom_Vault =>
            if Item_Count (Rec.Item_Ids) = 0 then
               return;
            end if;
            Gold_Cap := Max_Heirloom_Gold;
         when Mode_Heritage_Chronicle =>
            if Rec.Hero_Name (0) = 0 then
               return;
            end if;
            Gold_Cap := Max_Chronicle_Gold;
         when Mode_Ascended_NG_Plus =>
            if (Rec.Flags and Flag_Opt_In_NG_Plus) = 0 then
               Status := Div_Err_Unsupported;
               return;
            end if;
            Gold_Cap := Max_NG_Plus_Gold;
         when others =>
            return;
      end case;
      if Rec.Gold_Share > Gold_Cap
        or else Rec.Hero_Level not in 1 .. Max_Level_Value
        or else Rec.Base_Str > Max_Stat_Value
        or else Rec.Base_Dex > Max_Stat_Value
        or else Rec.Base_Int > Max_Stat_Value
        or else Rec.Base_Con > Max_Stat_Value
      then
         Status := Div_Err_Bounds;
      else
         Status := Div_Ok;
      end if;
   end Validate_Record;

   function Contains (Data : Receipt_State; Import_Id : U64) return Boolean is
     (for some I in 0 .. Data.Count - 1 =>
        Data.Entries (I).Import_Id = Import_Id);

   function Has_Import_Receipt (Import_Id : U64) return Boolean is
     (Contains (State, Import_Id));

   function Receipt_Count return Natural is (State.Count);

   procedure Redeem_Legacy_Record
     (Rec : Legacy_V2_Record; Outcome : out Carryover_Outcome;
      Status : out I32)
   is
      Rejected : Natural;
   begin
      Outcome :=
        (Starter_Books => [others => 0], Starter_Book_Count => 0,
         Substituted_Count => 0, Items => [others => (0, 0, Sub_Empty)],
         Migrated_From_V1 => False, others => 0);
      Validate_Record (Rec, Status);
      if Status /= Div_Ok then
         return;
      elsif Has_Import_Receipt (Rec.Import_Id) then
         Status := Div_Err_Duplicate;
         return;
      elsif State.Count = Max_Receipts then
         Status := Div_Err_Bounds;
         return;
      end if;

      Outcome.Mode := Rec.Mode;
      Outcome.Hero_Archetype := Rec.Hero_Archetype;
      Outcome.Awarded_Gold := Rec.Gold_Share;
      Outcome.Migrated_From_V1 := (Rec.Flags and Flag_Migrated_From_V1) /= 0;
      Preview_Item_Substitutions
        (Rec.Item_Ids, Outcome.Items, Outcome.Substituted_Count, Rejected, Status);
      Outcome.Enemy_Upscale_Pct := 100;
      case Rec.Mode is
         when Mode_Heirloom_Vault =>
            Outcome.Effective_Level :=
              U32'Min (Rec.Hero_Level, Max_Act1_Awaken_Level);
            Starter_Stats
              (Rec.Hero_Archetype, Outcome.Effective_Level, Outcome.Eff_Str,
               Outcome.Eff_Dex, Outcome.Eff_Int, Outcome.Eff_Con);
            Outcome.Passive_Trait_Id := 16#100# + Rec.Hero_Archetype;
         when Mode_Heritage_Chronicle =>
            Outcome.Effective_Level := 1;
            Starter_Stats
              (Rec.Hero_Archetype, 0, Outcome.Eff_Str, Outcome.Eff_Dex,
               Outcome.Eff_Int, Outcome.Eff_Con);
            Outcome.Passive_Trait_Id := 16#200# + Rec.Hero_Archetype;
            Outcome.Chronicle_Recap_Mask :=
              Rec.Chronicle_Flags or (Rec.Skill_Mask and Valid_Skill_Mask);
            for Bit in 0 .. 15 loop
               exit when Outcome.Starter_Book_Count = Max_Starter_Books;
               if (Rec.Skill_Mask and Shift_Left (U32'(1), Bit)) /= 0 then
                  Outcome.Starter_Books (Outcome.Starter_Book_Count) :=
                    16#300# + U32 (Bit);
                  Outcome.Starter_Book_Count := Outcome.Starter_Book_Count + 1;
               end if;
            end loop;
         when Mode_Ascended_NG_Plus =>
            Outcome.Effective_Level := Rec.Hero_Level;
            Outcome.Eff_Str := Rec.Base_Str;
            Outcome.Eff_Dex := Rec.Base_Dex;
            Outcome.Eff_Int := Rec.Base_Int;
            Outcome.Eff_Con := Rec.Base_Con;
            Outcome.Passive_Trait_Id := 16#400# + Rec.Hero_Archetype;
            Outcome.Chronicle_Recap_Mask := Rec.Chronicle_Flags;
            Outcome.Enemy_Upscale_Pct := 100 + U32'Min
              (300, (Rec.Hero_Level - 1) * 5 + U32 (Item_Count (Rec.Item_Ids)) * 10);
         when others =>
            Status := Div_Err_Invalid;
            return;
      end case;

      State.Entries (State.Count) := (Rec.Import_Id, Rec.Mode, Rec.Flags);
      State.Count := State.Count + 1;
      Status := Div_Ok;
   end Redeem_Legacy_Record;

   procedure Serialize_Receipts (Buffer : out Receipt_Buffer; Status : out I32) is
      Offset : Natural := 8;
   begin
      Buffer := [others => 0];
      Write_U32 (Buffer, 0, Receipt_Magic);
      Write_U32 (Buffer, 4, U32 (State.Count));
      for I in 0 .. State.Count - 1 loop
         Write_U64 (Buffer, Offset, State.Entries (I).Import_Id);
         Write_U32 (Buffer, Offset + 8, State.Entries (I).Mode);
         Write_U32 (Buffer, Offset + 12, State.Entries (I).Flags);
         Offset := Offset + 16;
      end loop;
      Seal (Buffer);
      Status := Div_Ok;
   end Serialize_Receipts;

   procedure Restore_Receipts (Buffer : Byte_Array; Status : out I32) is
      Staged : Receipt_State;
      Count : U32;
      Offset : Natural := 8;
      Id : U64;
   begin
      if Buffer'Length /= Receipt_Wire_Size then
         Status := Div_Err_Bounds;
         return;
      elsif Read_U32 (Buffer, 0) /= Receipt_Magic then
         Status := Div_Err_Invalid;
         return;
      elsif not Checksum_Matches (Buffer) then
         Status := Div_Err_Checksum;
         return;
      end if;
      Count := Read_U32 (Buffer, 4);
      if Count > Max_Receipts then
         Status := Div_Err_Bounds;
         return;
      end if;
      for I in 0 .. Natural (Count) - 1 loop
         Id := Read_U64 (Buffer, Offset);
         if Id = 0 then
            Status := Div_Err_Invalid;
            return;
         elsif Contains (Staged, Id) then
            Status := Div_Err_Duplicate;
            return;
         end if;
         Staged.Entries (I) :=
           (Id, Read_U32 (Buffer, Offset + 8), Read_U32 (Buffer, Offset + 12));
         if Staged.Entries (I).Mode not in Mode_Heirloom_Vault .. Mode_Ascended_NG_Plus
           or else (Staged.Entries (I).Flags and not Valid_Flags_Mask) /= 0
         then
            Status := Div_Err_Invalid;
            return;
         end if;
         Staged.Count := I + 1;
         Offset := Offset + 16;
      end loop;
      --  Only the declared entries survive restore. Unused slots stay zero.
      State := Staged;
      Status := Div_Ok;
   end Restore_Receipts;

   procedure Compute_Digest (Digest : out SHA256_Digest) is
      Ctx : Hash_Ctx;
   begin
      Put_U32_BE (Ctx, 16#4C45_4759#);  --  LEGY
      Put_U32_BE (Ctx, U32 (State.Count));
      for I in 0 .. State.Count - 1 loop
         Put_U64_BE (Ctx, State.Entries (I).Import_Id);
         Put_U32_BE (Ctx, State.Entries (I).Mode);
         Put_U32_BE (Ctx, State.Entries (I).Flags);
      end loop;
      Finalize (Ctx, Digest);
   end Compute_Digest;
end Divinity.Legacy;
