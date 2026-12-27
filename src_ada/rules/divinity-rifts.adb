with Interfaces; use Interfaces;

package body Divinity.Rifts is
   subtype Grid_X is Natural range 0 .. Max_Grid_W - 1;
   subtype Grid_Y is Natural range 0 .. Max_Grid_H - 1;
   type Room_Grid is array (Grid_X, Grid_Y) of Natural range 0 .. Max_Rooms;
   type Projected_Array is array (1 .. Max_Party) of Projected_Hero;
   type Room_Array is array (1 .. Max_Rooms) of Rift_Room;
   type Portal_Array is array (1 .. Max_Portals) of Rift_Portal;
   type Wave_Array is array (1 .. Max_Waves) of Spawn_Wave;
   type Cleared_Floor_Set is array (1 .. 65_535) of Boolean with Pack;

   type Rift_Arena is record
      Seed : U64 := 1;
      Floor : Positive := 1;
      Cleared_Floors, Best_Floor : Natural := 0;
      Cleared_Flags : Cleared_Floor_Set;
      Party_Count : Natural range 0 .. Max_Party := 0;
      Room_Count : Natural range 0 .. Max_Rooms := 0;
      Portal_Count : Natural range 0 .. Max_Portals := 0;
      Wave_Count : Natural range 0 .. Max_Waves := 0;
      Party : Projected_Array;
      Rooms : Room_Array;
      Portals : Portal_Array;
      Waves : Wave_Array;
      Grid : Room_Grid;
   end record;
   State : Rift_Arena := (Grid => [others => [others => 0]],
                          Cleared_Flags => [others => False], others => <>);

   procedure Clear_Floor is
   begin
      State.Room_Count := 0;
      State.Portal_Count := 0;
      State.Wave_Count := 0;
      State.Grid := [others => [others => 0]];
   end Clear_Floor;

   procedure Reset (Seed : U64 := 1) is
   begin
      State.Seed := Seed;
      State.Floor := 1;
      State.Cleared_Floors := 0;
      State.Cleared_Flags := [others => False];
      State.Best_Floor := 0;
      State.Party_Count := 0;
      Clear_Floor;
   end Reset;

   procedure Configure_Party (Count : Positive; Heroes : Party_Array; Status : out I32) is
      --  BD uses a larger stat scale. Level and resistance are already shared units.
      function Normalize (Raw : I32; Origin : Game_Origin; Minimum : I32 := 0)
        return I32
      is
         Value : constant I64 := I64 (Raw);
         Scaled : constant I64 := (if Origin = Origin_BD then Value * 2 / 3 else Value);
      begin
         return I32 (I64'Max (I64 (Minimum), I64'Min (Scaled, 100_000)));
      end Normalize;
   begin
      Status := Div_Err_Bounds;
      if Count > Max_Party then
         return;
      end if;

      for Slot in 1 .. Count loop
         declare
            Input : Hero_Input renames Heroes (Slot);
            Hero : Projected_Hero renames State.Party (Slot);
         begin
            Hero :=
              (Origin => Input.Origin, Archetype => Input.Archetype,
               Norm_Level => I32'Max (1, I32'Min (Input.Raw_Level, 100_000)),
               Norm_HP => Normalize (Input.Raw_HP, Input.Origin, 1),
               Norm_MP => Normalize (Input.Raw_MP, Input.Origin),
               Norm_Stam => Normalize (Input.Raw_Stam, Input.Origin),
               Norm_Str => Normalize (Input.Raw_Str, Input.Origin),
               Norm_Dex => Normalize (Input.Raw_Dex, Input.Origin),
               Norm_Int => Normalize (Input.Raw_Int, Input.Origin),
               Norm_Con => Normalize (Input.Raw_Con, Input.Origin),
               Norm_Armor => Normalize (Input.Raw_Armor, Input.Origin),
               Norm_Resist => I32'Max (-100, I32'Min (Input.Raw_Resist_Avg, 100)),
               Power_Score => 0, Active => True);
            Hero.Power_Score := U32
              (20 * Hero.Norm_Level + Hero.Norm_HP / 4
               + (Hero.Norm_MP + Hero.Norm_Stam) / 8
               + 2 * (Hero.Norm_Str + Hero.Norm_Dex + Hero.Norm_Int + Hero.Norm_Con)
               + Hero.Norm_Armor / 2 + Hero.Norm_Resist / 5);
         end;
      end loop;

      State.Party_Count := Count;
      Status := Div_Ok;
   end Configure_Party;

   function Next_Random (Cursor : in out U64) return U64 is
      Value : U64;
   begin
      Cursor := Cursor + 16#9E3779B97F4A7C15#;
      Value := Cursor;
      Value := (Value xor Shift_Right (Value, 30)) * 16#BF58476D1CE4E5B9#;
      Value := (Value xor Shift_Right (Value, 27)) * 16#94D049BB133111EB#;
      return Value xor Shift_Right (Value, 31);
   end Next_Random;

   procedure Generate_Floor (Seed : U64; Floor : Positive; Status : out I32) is
      type Direction is (North, East, South, West);
      Step_X : constant array (Direction) of Integer := [0, 1, 0, -1];
      Step_Y : constant array (Direction) of Integer := [-1, 0, 1, 0];
      Door : constant array (Direction) of U8 := [1, 2, 4, 8];
      Opposite : constant array (Direction) of Direction := [South, West, North, East];
      Party_Size : constant Positive := Positive'Max (1, State.Party_Count);
      Cursor : U64 := Seed xor Shift_Left (U64 (Generator_Version), 32) xor U64 (Floor);
      Party_Power : I64 := 0;

      function Roll (Limit : Positive) return Natural is
      begin
         return Natural (Next_Random (Cursor) mod U64 (Limit));
      end Roll;

      procedure Place_Room (Index : Positive; Kind : Room_Kind; X : Grid_X; Y : Grid_Y) is
         Width : constant Positive := 4 + Roll (5);
         Height : constant Positive := 4 + Roll (5);
      begin
         State.Rooms (Index) := (Kind, X, Y, Width, Height, 0, False, True);
         State.Grid (X, Y) := Index;
      end Place_Room;

      procedure Attach_Room (Index : Positive; Kind : Room_Kind) is
         Start_Room : constant Natural := Roll (Index - 1);
         Start_Direction : constant Natural := Roll (4);
         X, Y : Integer;
      begin
         --  Scan every neighbor from randomized offsets. Every proper subset
         --  of the grid has a free neighbor, so placement always succeeds.
         for Offset in 0 .. Index - 2 loop
            declare
               Parent : Rift_Room renames State.Rooms (1 + (Start_Room + Offset) mod (Index - 1));
            begin
               for Turn in 0 .. 3 loop
                  declare
                     Heading : constant Direction := Direction'Val ((Start_Direction + Turn) mod 4);
                  begin
                     X := Parent.Grid_X + Step_X (Heading);
                     Y := Parent.Grid_Y + Step_Y (Heading);
                     if X in Grid_X and then Y in Grid_Y and then State.Grid (X, Y) = 0 then
                        Place_Room (Index, Kind, X, Y);
                        Parent.Door_Mask := Parent.Door_Mask or Door (Heading);
                        State.Rooms (Index).Door_Mask := Door (Opposite (Heading));
                        return;
                     end if;
                  end;
               end loop;
            end;
         end loop;
         raise Program_Error with "Rift grid has no free neighbor";
      end Attach_Room;

      procedure Add_Wave (Room_Index : Positive; Boss : Boolean) is
         Wave : Spawn_Wave renames State.Waves (State.Wave_Count + 1);
      begin
         State.Wave_Count := State.Wave_Count + 1;
         Wave.Room_Index := Room_Index;
         Wave.Count := Natural'Min
           (Max_Spawns_Per_Wave, 1 + Party_Size + (Floor - 1) / 4 + Roll (2));
         Wave.Active := True;
         for Index in Wave.Entries'Range loop
            Wave.Entries (Index) := (others => <>);
         end loop;
         for Index in 1 .. Wave.Count loop
            declare
               Spawn : Spawn_Entry renames Wave.Entries (Index);
               Boost : constant Natural := Roll (3);
               Tier : constant I64 := I64 (Floor) + I64 (Boost);
               Affix_Start : constant Natural := Roll (Affix_Kind'Pos (Affix_Kind'Last) + 1);
               Affix_Count : constant Natural := Natural'Min
                 (Affix_Kind'Pos (Affix_Kind'Last) + 1, Floor / 3 + Boolean'Pos (Boss));
            begin
               Spawn.Active := True;
               Spawn.Is_Boss := Boss and then Index = 1;
               Spawn.Tier := Positive (I64'Min (Tier, I64 (Positive'Last)));
               Spawn.HP := Natural (I64'Min
                 (I64 (Natural'Last), (40 + 18 * Tier + Party_Power / 8)
                  * I64 (Party_Size + 1) * (1 + 3 * Boolean'Pos (Spawn.Is_Boss))));
               Spawn.Damage := Natural (I64'Min
                 (I64 (Natural'Last), (6 + 4 * Tier + I64 (Party_Size) + Party_Power / 32)
                  * (1 + Boolean'Pos (Spawn.Is_Boss))));
               for Offset in 1 .. Affix_Count loop
                  Spawn.Affixes (Affix_Kind'Val
                    ((Affix_Start + Offset - 1) mod (Affix_Kind'Pos (Affix_Kind'Last) + 1))) := True;
               end loop;
               if Spawn.Is_Boss then
                  declare
                     Mutator_Total : constant Positive := Boss_Mutator_Kind'Pos
                       (Boss_Mutator_Kind'Last) + 1;
                     First : constant Natural := Roll (Mutator_Total);
                  begin
                     for Offset in 0 .. Natural'Min (Mutator_Total - 1, (Floor - 1) / 6) loop
                        Spawn.Mutators (Boss_Mutator_Kind'Val ((First + Offset) mod Mutator_Total)) :=
                          True;
                     end loop;
                  end;
               end if;
            end;
         end loop;
      end Add_Wave;

      Combat_Count : constant Positive := 1 + Roll (Max_Waves - 1);
      Extra_Count : constant Natural := Roll (Max_Rooms - Combat_Count - 3);
      Room_Count : constant Positive := Combat_Count + Extra_Count + 4;
      --  0 is the entrance/exit outside the generated floor.
      Start_X : constant Grid_X := Roll (Max_Grid_W);
      Start_Y : constant Grid_Y := Roll (Max_Grid_H);
   begin
      if Floor > 65_535 then
         Status := Div_Err_Bounds;
         return;
      end if;

      for Slot in 1 .. State.Party_Count loop
         Party_Power := Party_Power + I64 (State.Party (Slot).Power_Score);
      end loop;
      Party_Power := Party_Power / I64 (Party_Size);

      if Seed /= State.Seed then
         State.Cleared_Floors := 0;
         State.Cleared_Flags := [others => False];
         State.Best_Floor := 0;
      end if;
      Clear_Floor;
      State.Seed := Seed;
      State.Floor := Floor;
      State.Best_Floor := Natural'Max (State.Best_Floor, Floor);

      Place_Room (1, Room_Start, Start_X, Start_Y);
      for Index in 2 .. Combat_Count + 1 loop
         Attach_Room (Index, Room_Combat);
         Add_Wave (Index, False);
      end loop;
      Attach_Room (Combat_Count + 2, Room_Treasure);
      Attach_Room (Combat_Count + 3, Room_Shrine);
      for Index in Combat_Count + 4 .. Room_Count - 1 loop
         Attach_Room (Index, (if Roll (2) = 0 then Room_Treasure else Room_Shrine));
      end loop;
      Attach_Room (Room_Count, Room_Boss);
      Add_Wave (Room_Count, True);

      State.Room_Count := Room_Count;
      State.Portals (1) := (From_Room => 1, To_Room => 0, Floor_Delta => -1, Active => True);
      if Floor < 65_535 then
         State.Portals (2) :=
           (From_Room => Room_Count, To_Room => 1, Floor_Delta => 1, Active => True);
         State.Portal_Count := 2;
      else
         State.Portals (2) := (others => <>);
         State.Portal_Count := 1;
      end if;
      Status := Div_Ok;
   end Generate_Floor;

   procedure Clear_Room (Index : Positive; Status : out I32) is
   begin
      if Index > State.Room_Count or else not State.Rooms (Index).Active then
         Status := Div_Err_Bounds;
      else
         State.Rooms (Index).Cleared := True;
         Status := Div_Ok;
      end if;
   end Clear_Room;

   procedure Advance_Floor (Status : out I32) is
      Old_Floor : constant Positive := State.Floor;
   begin
      if State.Room_Count = 0 then
         Status := Div_Err_Invalid;
         return;
      end if;
      for I in 1 .. State.Room_Count loop
         if State.Rooms (I).Active
           and then State.Rooms (I).Kind in Room_Combat | Room_Boss
           and then not State.Rooms (I).Cleared
         then
            Status := Div_Err_Invalid;
            return;
         end if;
      end loop;
      if State.Floor > 65_535 or else State.Cleared_Floors = Natural'Last then
         Status := Div_Err_Bounds;
      elsif State.Floor = 65_535 then
         if not State.Cleared_Flags (State.Floor) then
            State.Cleared_Flags (State.Floor) := True;
            State.Cleared_Floors := State.Cleared_Floors + 1;
         end if;
         Status := Div_Err_Bounds;
      else
         Generate_Floor (State.Seed, Old_Floor + 1, Status);
         if Status = Div_Ok then
            if not State.Cleared_Flags (Old_Floor) then
               State.Cleared_Flags (Old_Floor) := True;
               State.Cleared_Floors := State.Cleared_Floors + 1;
            end if;
         end if;
      end if;
   end Advance_Floor;

   type Code_Bytes is array (Natural range 0 .. 14) of U8;
   Alphabet : constant String := "0123456789ABCDEFGHJKMNPQRSTVWXYZ";

   function CRC (Data : Code_Bytes) return U16 is
      Value : U16 := 16#FFFF#;
   begin
      for I in 0 .. 12 loop
         Value := Value xor Shift_Left (U16 (Data (I)), 8);
         for Bit in 1 .. 8 loop
            if (Value and 16#8000#) /= 0 then
               Value := Shift_Left (Value, 1) xor 16#1021#;
            else
               Value := Shift_Left (Value, 1);
            end if;
         end loop;
      end loop;
      return Value;
   end CRC;

   procedure Encode_Seed_Code
     (Seed : U64; Floor, Party_Count : Positive; Code : out Seed_Code; Status : out I32)
   is
      Data : Code_Bytes := [others => 0];
      Check : U16;
      Value : Natural;
   begin
      Code := [others => '0'];
      Status := Div_Err_Bounds;
      if Floor > 65_535 or else Party_Count > Max_Party then
         return;
      end if;
      Data (0) := U8 (Generator_Version);
      for I in 0 .. 7 loop
         Data (I + 1) := U8'Mod (Shift_Right (Seed, (7 - I) * 8));
      end loop;
      Data (9) := U8 (Floor / 256);
      Data (10) := U8 (Floor mod 256);
      Data (11) := U8 (Party_Count);
      Check := CRC (Data);
      Data (13) := U8 (Shift_Right (Check, 8));
      Data (14) := U8'Mod (Check);
      for I in 0 .. 23 loop
         Value := 0;
         for J in 0 .. 4 loop
            declare
               Bit : constant Natural := I * 5 + J;
            begin
               Value := Value * 2 + Natural (Shift_Right (Data (Bit / 8), 7 - Bit mod 8) and 1);
            end;
         end loop;
         Code (I + 1) := Alphabet (Value + 1);
      end loop;
      Status := Div_Ok;
   end Encode_Seed_Code;

   procedure Decode_Seed_Code
     (Code : Seed_Code; Version : out U32; Seed : out U64;
      Floor, Party_Count : out Positive; Status : out I32)
   is
      Data : Code_Bytes := [others => 0];
      Ch : Character;
      Value : Natural;
      Found : Boolean;
      F, P : Natural;
   begin
      Version := 0; Seed := 0; Floor := 1; Party_Count := 1;
      Status := Div_Err_Invalid;
      for I in 0 .. 23 loop
         Ch := Code (I + 1);
         if Ch in 'a' .. 'z' then
            Ch := Character'Val (Character'Pos (Ch) - 32);
         end if;
         Found := False;
         Value := 0;
         for J in Alphabet'Range loop
            if Alphabet (J) = Ch then
               Value := J - 1;
               Found := True;
               exit;
            end if;
         end loop;
         if not Found then
            return;
         end if;
         for J in 0 .. 4 loop
            declare
               Bit : constant Natural := I * 5 + J;
            begin
               if (Value / (2 ** (4 - J))) mod 2 = 1 then
                  Data (Bit / 8) := Data (Bit / 8) or Shift_Left (U8 (1), 7 - Bit mod 8);
               end if;
            end;
         end loop;
      end loop;
      if CRC (Data) /= Shift_Left (U16 (Data (13)), 8) + U16 (Data (14)) then
         Status := Div_Err_Checksum; return;
      end if;
      Version := U32 (Data (0));
      if Version /= Generator_Version then
         Status := Div_Err_Version; return;
      end if;
      if Data (12) /= 0 or else (Data (11) and 16#F8#) /= 0 then
         return;
      end if;
      for I in 1 .. 8 loop
         Seed := Shift_Left (Seed, 8) or U64 (Data (I));
      end loop;
      F := Natural (Data (9)) * 256 + Natural (Data (10));
      P := Natural (Data (11) and 7);
      if F = 0 or else P = 0 or else P > Max_Party then
         Status := Div_Err_Bounds; return;
      end if;
      Floor := F; Party_Count := P; Status := Div_Ok;
   end Decode_Seed_Code;

   function Get_Seed return U64 is (State.Seed);
   function Get_Current_Floor return Positive is (State.Floor);
   function Get_Party_Count return Natural is (State.Party_Count);
   function Get_Room_Count return Natural is (State.Room_Count);
   function Get_Portal_Count return Natural is (State.Portal_Count);
   function Get_Wave_Count return Natural is (State.Wave_Count);

   procedure Get_Projected_Hero (Slot : Positive; Hero : out Projected_Hero; Status : out I32) is
   begin
      Hero := (others => <>); Status := Div_Err_Bounds;
      if Slot <= State.Party_Count then Hero := State.Party (Slot); Status := Div_Ok; end if;
   end Get_Projected_Hero;
   procedure Get_Room (Index : Positive; Room : out Rift_Room; Status : out I32) is
   begin
      Room := (others => <>); Status := Div_Err_Bounds;
      if Index <= State.Room_Count then Room := State.Rooms (Index); Status := Div_Ok; end if;
   end Get_Room;
   procedure Get_Portal (Index : Positive; Portal : out Rift_Portal; Status : out I32) is
   begin
      Portal := (others => <>); Status := Div_Err_Bounds;
      if Index <= State.Portal_Count then Portal := State.Portals (Index); Status := Div_Ok; end if;
   end Get_Portal;
   procedure Get_Wave (Index : Positive; Wave : out Spawn_Wave; Status : out I32) is
   begin
      Wave := (others => <>); Status := Div_Err_Bounds;
      if Index <= State.Wave_Count then Wave := State.Waves (Index); Status := Div_Ok; end if;
   end Get_Wave;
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
   begin
      Put (16#52494654#); Put (Generator_Version); Put_64 (State.Seed);
      Put (U32 (State.Floor)); Put (U32 (State.Cleared_Floors));
      for Base in 0 .. 2047 loop
         declare
            Word : U32 := 0;
         begin
            for Bit in 0 .. 31 loop
               declare
                  Floor_Idx : constant Positive := Base * 32 + Bit + 1;
               begin
                  if Floor_Idx <= 65_535 and then State.Cleared_Flags (Floor_Idx) then
                     Word := Word or Shift_Left (U32 (1), Bit);
                  end if;
               end;
            end loop;
            Put (Word);
         end;
      end loop;
      Put (U32 (State.Best_Floor)); Put (U32 (State.Party_Count));
      for I in 1 .. State.Party_Count loop
         declare
            H : Projected_Hero renames State.Party (I);
         begin
            Put (Game_Origin'Pos (H.Origin)); Put (Hero_Archetype'Pos (H.Archetype));
            Put (U32'Mod (H.Norm_Level)); Put (U32'Mod (H.Norm_HP));
            Put (U32'Mod (H.Norm_MP)); Put (U32'Mod (H.Norm_Stam));
            Put (U32'Mod (H.Norm_Str)); Put (U32'Mod (H.Norm_Dex));
            Put (U32'Mod (H.Norm_Int)); Put (U32'Mod (H.Norm_Con));
            Put (U32'Mod (H.Norm_Armor)); Put (U32'Mod (H.Norm_Resist));
            Put (H.Power_Score); Put (Boolean'Pos (H.Active));
         end;
      end loop;
      Put (U32 (State.Room_Count));
      for I in 1 .. State.Room_Count loop
         declare
            R : Rift_Room renames State.Rooms (I);
         begin
            Put (Room_Kind'Pos (R.Kind)); Put (U32 (R.Grid_X)); Put (U32 (R.Grid_Y));
            Put (U32 (R.Width)); Put (U32 (R.Height)); Put (U32 (R.Door_Mask));
            Put (Boolean'Pos (R.Cleared)); Put (Boolean'Pos (R.Active));
         end;
      end loop;
      Put (U32 (State.Portal_Count));
      for I in 1 .. State.Portal_Count loop
         declare
            P : Rift_Portal renames State.Portals (I);
         begin
            Put (U32 (P.From_Room)); Put (U32 (P.To_Room));
            Put (U32'Mod (P.Floor_Delta)); Put (Boolean'Pos (P.Active));
         end;
      end loop;
      Put (U32 (State.Wave_Count));
      for I in 1 .. State.Wave_Count loop
         declare
            W : Spawn_Wave renames State.Waves (I);
         begin
            Put (U32 (W.Room_Index)); Put (U32 (W.Count)); Put (Boolean'Pos (W.Active));
            for J in 1 .. W.Count loop
               declare
                  E : Spawn_Entry renames W.Entries (J);
               begin
                  Put (U32 (E.Tier)); Put (U32 (E.HP)); Put (U32 (E.Damage));
                  Put (Boolean'Pos (E.Is_Boss));
                  for A of E.Affixes loop Put (Boolean'Pos (A)); end loop;
                  for M of E.Mutators loop Put (Boolean'Pos (M)); end loop;
                  Put (Boolean'Pos (E.Active));
               end;
            end loop;
         end;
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

   procedure Get_Save_Scope (Scope : out Rift_Save_Scope) is
      Cursor : U64 := 16#5249465453415645# xor State.Seed
        xor Shift_Left (U64 (Generator_Version), 32);
   begin
      Scope.Campaign_Id := Campaign_Rift;
      Scope.Scope_Id := Next_Random (Cursor);
      Scope.Generator_Version := Generator_Version;
      Scope.Seed := State.Seed;
      Scope.Current_Floor := State.Floor;
      Scope.Cleared_Floors := State.Cleared_Floors;
      Scope.Best_Floor := State.Best_Floor;
      Scope.Party_Count := Positive'Max (1, State.Party_Count);
      Compute_Digest (Scope.State_Digest);
      Scope.Valid := State.Room_Count > 0;
   end Get_Save_Scope;
end Divinity.Rifts;
