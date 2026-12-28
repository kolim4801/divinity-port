with Ada.Unchecked_Conversion;
with Interfaces; use Interfaces;

package body Divinity.Core is
   World_Limit : constant Q16_16 := 1024 * 65536;
   subtype World_Coordinate is Q16_16 range -World_Limit .. World_Limit;
   type RNG_Words is array (0 .. 3) of U64;
   type Arena is record
      Initialized : Boolean;
      Tick : U64;
      Campaign_Id, Rules_Flags, Door_Open_Mask, Light_Version : U32;
      RNG_State : RNG_Words;
      Players : FFI.Snapshot_Players;
      EAX_Preset : U32;
   end record;

   State : Arena :=
     (Initialized => False, Tick => 0, Campaign_Id => 0, Rules_Flags => 0,
      Door_Open_Mask => 0, Light_Version => 0, RNG_State => [others => 0],
      Players =>
        [others => (Entity_Id | Reserved => 0,
                    Pos_X_Q16 | Pos_Y_Q16 | HP | Max_HP => 0,
                    Mana | Max_Mana => 0,
                    Status_Flags | Active | Cc_Ticks | Level => 0)],
      EAX_Preset => 0);

   Magic : constant U32 := 16#44495653#;
   Header_Size : constant := 12;
   Digest_Start : constant := Snapshot_Size - 32;
   Payload_Size : constant U32 := Digest_Start - Header_Size;

   function Valid_Config (Campaign_Id, Rules_Flags : U32) return Boolean is
     (Campaign_Id in Campaign_DD1 .. Campaign_Rift
      and then (Rules_Flags and not Rule_Mask) = 0);

   function Move (Position : Q16_16; Axis : I16) return Q16_16
     with Pre => Position in World_Coordinate,
          Post => Move'Result in World_Coordinate
   is
      -- A full-scale input moves two world units per tick.
      Next : constant I64 := I64 (Position) + I64 (Axis) * 4;
   begin
      return Q16_16 (I64'Max (-I64 (World_Limit),
                             I64'Min (I64 (World_Limit), Next)));
   end Move;

   procedure Seed_RNG (Words : out RNG_Words; Seed : U64) is
      Cursor : U64 := Seed;
      Mixed : U64;
   begin
      for Word of Words loop
         Cursor := Cursor + 16#9E3779B97F4A7C15#;
         Mixed := Cursor;
         Mixed := (Mixed xor Shift_Right (Mixed, 30)) * 16#BF58476D1CE4E5B9#;
         Mixed := (Mixed xor Shift_Right (Mixed, 27)) * 16#94D049BB133111EB#;
         Word := Mixed xor Shift_Right (Mixed, 31);
      end loop;
   end Seed_RNG;

   procedure Next_U64 (Words : in out RNG_Words; Value : out U64) is
      Temp : constant U64 := Shift_Left (Words (1), 17);
   begin
      Value := Rotate_Left (Words (1) * 5, 7) * 9;
      Words (2) := Words (2) xor Words (0);
      Words (3) := Words (3) xor Words (1);
      Words (1) := Words (1) xor Words (2);
      Words (0) := Words (0) xor Words (3);
      Words (2) := Words (2) xor Temp;
      Words (3) := Rotate_Left (Words (3), 45);
   end Next_U64;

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

   procedure Put
     (Data : in out Byte_Array; Cursor : in out Natural;
      Value : U64; Width : Positive)
   is
   begin
      for Index in reverse 0 .. Width - 1 loop
         Data (Cursor) := U8 (Shift_Right (Value, Index * 8) and 16#FF#);
         Cursor := Cursor + 1;
      end loop;
   end Put;

   function Get
     (Data : Byte_Array; Cursor : in out Natural; Width : Positive) return U64
   is
      Value : U64 := 0;
   begin
      for Index in 1 .. Width loop
         Value := Shift_Left (Value, 8) or U64 (Data (Cursor));
         Cursor := Cursor + 1;
      end loop;
      return Value;
   end Get;

   procedure Compute_SHA256 (Data : Byte_Array; Digest : out SHA256_Digest) is
      Hash : Hash_Words := Initial_Hash;
      Words : Round_Words;
      Chunk : Byte_Array (0 .. 63);
      Chunk_Count : constant Positive := (Data'Length + 72) / 64;
      Padded_Size : constant Positive := Chunk_Count * 64;
      Bits : constant U64 := U64 (Data'Length) * 8;
      Offset, Cursor : Natural;
      A, B, C, D, E, F, G, H, S0, S1, T1, T2 : U32;
   begin
      for Block_Index in 0 .. Chunk_Count - 1 loop
         for Index in Chunk'Range loop
            Offset := Block_Index * 64 + Index;
            if Offset < Data'Length then
               Chunk (Index) := Data (Data'First + Offset);
            elsif Offset = Data'Length then
               Chunk (Index) := 16#80#;
            elsif Offset >= Padded_Size - 8 then
               Chunk (Index) :=
                 U8 (Shift_Right (Bits, (Padded_Size - 1 - Offset) * 8)
                     and 16#FF#);
            else
               Chunk (Index) := 0;
            end if;
         end loop;
         Cursor := 0;
         for Index in 0 .. 15 loop
            Words (Index) := U32 (Get (Chunk, Cursor, 4));
         end loop;
         for Index in 16 .. 63 loop
            T1 := Words (Index - 15);
            T2 := Words (Index - 2);
            S0 := Rotate_Right (T1, 7) xor Rotate_Right (T1, 18)
              xor Shift_Right (T1, 3);
            S1 := Rotate_Right (T2, 17) xor Rotate_Right (T2, 19)
              xor Shift_Right (T2, 10);
            Words (Index) := Words (Index - 16) + S0 + Words (Index - 7) + S1;
         end loop;

         A := Hash (0);
         B := Hash (1);
         C := Hash (2);
         D := Hash (3);
         E := Hash (4);
         F := Hash (5);
         G := Hash (6);
         H := Hash (7);
         for Index in Words'Range loop
            S0 := Rotate_Right (A, 2) xor Rotate_Right (A, 13)
              xor Rotate_Right (A, 22);
            S1 := Rotate_Right (E, 6) xor Rotate_Right (E, 11)
              xor Rotate_Right (E, 25);
            T1 := H + S1 + ((E and F) xor ((not E) and G))
              + Round_Constants (Index) + Words (Index);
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
      end loop;
      Cursor := 0;
      for Word of Hash loop
         Put (Digest.Bytes, Cursor, U64 (Word), 4);
      end loop;
   end Compute_SHA256;

   function To_I32 is new Ada.Unchecked_Conversion (U32, I32);
   function To_U32 is new Ada.Unchecked_Conversion (I32, U32);

   procedure Init (Campaign_Id, Rules_Flags : U32; Seed : U64; Status : out I32) is
   begin
      if not Valid_Config (Campaign_Id, Rules_Flags) then
         Status := Div_Err_Invalid;
         return;
      end if;

      State.Initialized := True;
      State.Campaign_Id := Campaign_Id;
      State.Rules_Flags := Rules_Flags;
      Reset (Seed, Status);
   end Init;

   procedure Reset (Seed : U64; Status : out I32) is
   begin
      if not State.Initialized then
         Status := Div_Err_Invalid;
         return;
      end if;

      State.Tick := 0;
      State.Door_Open_Mask := 0;
      State.Light_Version := 0;
      State.EAX_Preset := 0;
      Seed_RNG (State.RNG_State, Seed);
      for Index in Player_Index loop
         State.Players (Index) :=
           (Entity_Id => U32 (Index) + 1, HP => 100, Max_HP => 100,
            Mana => 25, Max_Mana => 25, Level => 1, Reserved => 0,
            Pos_X_Q16 | Pos_Y_Q16 => 0, Status_Flags | Active | Cc_Ticks => 0);
      end loop;
      Status := Div_Ok;
   end Reset;

   procedure Step_Tick
     (Inputs : FFI.Tick_Input_Batch; Render : out FFI.Render_Snapshot;
      Audio : out FFI.Audio_Event_Batch; Status : out I32)
   is
      Active_Count : U32 := 0;
      Random : U64;
      Bit : U32;
      Cue : U16;
   begin
      if not State.Initialized then
         Status := Div_Err_Invalid;
         return;
      elsif State.Tick = U64'Last then
         Status := Div_Err_Bounds;
         return;
      end if;

      State.Tick := State.Tick + 1;
      Next_U64 (State.RNG_State, Random);
      Audio := (Tick => State.Tick, Count => 0, EAX_Preset => State.EAX_Preset,
                Events => [others => (Event_Kind | Cue_Id | Gain_Q12 | Flags => 0,
                                      World_X | World_Y => 0)]);

      for Index in Player_Index loop
         declare
            Player : FFI.Player_Snapshot renames State.Players (Index);
            Input : FFI.Input_Frame renames Inputs.Players (Index);
         begin
            Bit := Shift_Left (U32'(1), Index);
            Player.Active := 0;
            if Input.Active /= 0 or else (Inputs.Active_Mask and Bit) /= 0 then
               Player.Active := 1;
               Active_Count := Active_Count + 1;
               Player.Pos_X_Q16 := Move (Player.Pos_X_Q16, Input.Move_X);
               Player.Pos_Y_Q16 := Move (Player.Pos_Y_Q16, Input.Move_Y);
               Cue := 0;
               if (Input.Buttons and 1) /= 0 then
                  State.Door_Open_Mask := State.Door_Open_Mask xor Bit;
                  State.Light_Version := State.Light_Version + 1;
                  Cue := 1;
               elsif Input.Move_X /= 0 or else Input.Move_Y /= 0 then
                  Cue := 2 + U16 (Shift_Right (Random, Index) and 1);
               end if;

               if Cue /= 0 then
                  Audio.Events (Natural (Audio.Count)) :=
                    (Event_Kind => (if Cue = 1 then 1 else 2), Cue_Id => Cue,
                     World_X => Player.Pos_X_Q16, World_Y => Player.Pos_Y_Q16,
                     Gain_Q12 => 4096, Flags => 0);
                  Audio.Count := Audio.Count + 1;
               end if;
            end if;
         end;
      end loop;

      Render :=
        (Tick => State.Tick, Campaign_Id => State.Campaign_Id,
         Rules_Flags => State.Rules_Flags, Entity_Count => Active_Count,
         Door_Open_Mask => State.Door_Open_Mask, Light_Version => State.Light_Version,
         Reserved => 0, Players => State.Players);
      Status := Div_Ok;
   end Step_Tick;

   procedure Serialize (Buffer : out Snapshot_Buffer; Status : out I32) is
      Cursor : Natural := 0;
      Digest : SHA256_Digest;
   begin
      if not State.Initialized then
         Status := Div_Err_Invalid;
         return;
      end if;

      Put (Buffer, Cursor, U64 (Magic), 4);
      Put (Buffer, Cursor, U64 (ABI_Version), 4);
      Put (Buffer, Cursor, U64 (Payload_Size), 4);
      Put (Buffer, Cursor, State.Tick, 8);
      Put (Buffer, Cursor, U64 (State.Campaign_Id), 4);
      Put (Buffer, Cursor, U64 (State.Rules_Flags), 4);
      Put (Buffer, Cursor, U64 (State.Door_Open_Mask), 4);
      Put (Buffer, Cursor, U64 (State.Light_Version), 4);
      Put (Buffer, Cursor, U64 (State.EAX_Preset), 4);
      for Word of State.RNG_State loop
         Put (Buffer, Cursor, Word, 8);
      end loop;
      for Player of State.Players loop
         Put (Buffer, Cursor, U64 (Player.Entity_Id), 4);
         Put (Buffer, Cursor, U64 (To_U32 (Player.Pos_X_Q16)), 4);
         Put (Buffer, Cursor, U64 (To_U32 (Player.Pos_Y_Q16)), 4);
         Put (Buffer, Cursor, U64 (To_U32 (Player.HP)), 4);
         Put (Buffer, Cursor, U64 (To_U32 (Player.Max_HP)), 4);
         Put (Buffer, Cursor, U64 (Player.Mana), 2);
         Put (Buffer, Cursor, U64 (Player.Max_Mana), 2);
         Put (Buffer, Cursor, U64 (Player.Status_Flags), 1);
         Put (Buffer, Cursor, U64 (Player.Active), 1);
         Put (Buffer, Cursor, U64 (Player.CC_Ticks), 1);
         Put (Buffer, Cursor, U64 (Player.Level), 1);
         Put (Buffer, Cursor, U64 (Player.Reserved), 4);
      end loop;
      pragma Assert (Cursor = Digest_Start);
      Compute_SHA256 (Buffer (0 .. Digest_Start - 1), Digest);
      Buffer (Digest_Start .. Buffer'Last) := Digest.Bytes;
      Status := Div_Ok;
   end Serialize;

   procedure State_SHA256 (Digest : out SHA256_Digest; Status : out I32) is
      Buffer : Snapshot_Buffer;
   begin
      Serialize (Buffer, Status);
      if Status = Div_Ok then
         Compute_SHA256 (Buffer, Digest);
      end if;
   end State_SHA256;

   procedure Decode_Snapshot
     (Buffer : Snapshot_Buffer; Candidate : out Arena; Status : out I32)
   is
      Cursor : Natural := 0;
      Digest : SHA256_Digest;
   begin
      Candidate :=
        (Initialized => False, Tick => 0, Campaign_Id => 0, Rules_Flags => 0,
         Door_Open_Mask => 0, Light_Version => 0, RNG_State => [others => 0],
         Players =>
           [others => (Entity_Id | Reserved => 0,
                       Pos_X_Q16 | Pos_Y_Q16 | HP | Max_HP => 0,
                       Mana | Max_Mana => 0,
                       Status_Flags | Active | Cc_Ticks | Level => 0)],
         EAX_Preset => 0);
      if Get (Buffer, Cursor, 4) /= U64 (Magic) then
         Status := Div_Err_Invalid;
         return;
      elsif Get (Buffer, Cursor, 4) /= U64 (ABI_Version) then
         Status := Div_Err_Version;
         return;
      elsif Get (Buffer, Cursor, 4) /= U64 (Payload_Size) then
         Status := Div_Err_Bounds;
         return;
      end if;

      Compute_SHA256 (Buffer (0 .. Digest_Start - 1), Digest);
      if Digest.Bytes /= Buffer (Digest_Start .. Buffer'Last) then
         Status := Div_Err_Checksum;
         return;
      end if;

      Candidate.Initialized := True;
      Candidate.Tick := Get (Buffer, Cursor, 8);
      Candidate.Campaign_Id := U32 (Get (Buffer, Cursor, 4));
      Candidate.Rules_Flags := U32 (Get (Buffer, Cursor, 4));
      Candidate.Door_Open_Mask := U32 (Get (Buffer, Cursor, 4));
      Candidate.Light_Version := U32 (Get (Buffer, Cursor, 4));
      Candidate.EAX_Preset := U32 (Get (Buffer, Cursor, 4));
      if not Valid_Config (Candidate.Campaign_Id, Candidate.Rules_Flags) then
         Status := Div_Err_Invalid;
         return;
      end if;

      for Word of Candidate.RNG_State loop
         Word := Get (Buffer, Cursor, 8);
      end loop;
      if Candidate.RNG_State = [0, 0, 0, 0]
        or else Candidate.Door_Open_Mask >= 2 ** Max_Players
      then
         Status := Div_Err_Bounds;
         return;
      end if;

      for Player of Candidate.Players loop
         Player.Entity_Id := U32 (Get (Buffer, Cursor, 4));
         Player.Pos_X_Q16 := To_I32 (U32 (Get (Buffer, Cursor, 4)));
         Player.Pos_Y_Q16 := To_I32 (U32 (Get (Buffer, Cursor, 4)));
         Player.HP := To_I32 (U32 (Get (Buffer, Cursor, 4)));
         Player.Max_HP := To_I32 (U32 (Get (Buffer, Cursor, 4)));
         Player.Mana := U16 (Get (Buffer, Cursor, 2));
         Player.Max_Mana := U16 (Get (Buffer, Cursor, 2));
         Player.Status_Flags := U8 (Get (Buffer, Cursor, 1));
         Player.Active := U8 (Get (Buffer, Cursor, 1));
         Player.CC_Ticks := U8 (Get (Buffer, Cursor, 1));
         Player.Level := U8 (Get (Buffer, Cursor, 1));
         Player.Reserved := U32 (Get (Buffer, Cursor, 4));
         if Player.Active > 1 or else Player.Reserved /= 0 then
            Status := Div_Err_Invalid;
            return;
         elsif Player.Pos_X_Q16 not in World_Coordinate
           or else Player.Pos_Y_Q16 not in World_Coordinate
           or else Player.HP < 0 or else Player.HP > Player.Max_HP
           or else Player.Mana > Player.Max_Mana
         then
            Status := Div_Err_Bounds;
            return;
         end if;
      end loop;
      pragma Assert (Cursor = Digest_Start);
      Status := Div_Ok;
   end Decode_Snapshot;

   procedure Validate (Buffer : Snapshot_Buffer; Status : out I32) is
      Candidate : Arena;
   begin
      Decode_Snapshot (Buffer, Candidate, Status);
   end Validate;

   procedure Restore (Buffer : Snapshot_Buffer; Status : out I32) is
      Candidate : Arena;
   begin
      Decode_Snapshot (Buffer, Candidate, Status);
      if Status = Div_Ok then
         State := Candidate;
      end if;
   end Restore;
end Divinity.Core;
