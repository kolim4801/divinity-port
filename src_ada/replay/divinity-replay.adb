with Interfaces; use Interfaces;

package body Divinity.Replay is
   Zero_Digest : constant SHA256_Digest := (Bytes => [others => 0]);
   Empty_Meta : constant Autosave_Meta := (False, Slot_Empty, 0, 0, 0, (Bytes => [others => 0]));
   Empty_Event : constant Script_Event := (0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
   In_Sync : constant Divergence_State := (False, False, 0, (Bytes => [others => 0]), (Bytes => [others => 0]));
   Default_Interval : constant U64 := 30;

   --  Staging separately keeps the previous generation available on abort.
   type Slot_Table is array (Autosave_Slot_Index) of Autosave_Meta;
   Committed, Pending : Slot_Table :=
     [others => (False, Slot_Empty, 0, 0, 0, (Bytes => [others => 0]))];
   Latest_Slot, Next_Slot : Autosave_Slot_Index := 0;

   --  Playback retains every event for rewind, so a full ring rejects writes.
   Events : array (0 .. Max_Script_Events - 1) of Script_Event;
   Event_Count, Replay_Cursor : Natural range 0 .. Max_Script_Events := 0;

   subtype Checkpoint_Index is Natural range 0 .. Max_Checkpoints - 1;
   subtype Checkpoint_Count is Natural range 0 .. Max_Checkpoints;
   Checkpoints : array (Checkpoint_Index) of Checkpoint_Record;
   Oldest : Checkpoint_Index := 0;
   Used : Checkpoint_Count := 0;
   Interval : U64 := Default_Interval;
   Divergence : Divergence_State :=
     (False, False, 0, (Bytes => [others => 0]), (Bytes => [others => 0]));

   procedure Reset is
   begin
      Committed := [others => Empty_Meta];
      Pending := [others => Empty_Meta];
      Latest_Slot := 0;
      Next_Slot := 0;
      Event_Count := 0;
      Replay_Cursor := 0;
      Oldest := 0;
      Used := 0;
      Interval := Default_Interval;
      Divergence := In_Sync;
   end Reset;

   function Next_Autosave_Slot return Autosave_Slot_Index is
      Slot : Autosave_Slot_Index := Next_Slot;
   begin
      for Attempt in Autosave_Slot_Index loop
         if Pending (Slot).State /= Slot_Pending then
            return Slot;
         end if;
         Slot := (Slot + 1) mod Autosave_Slot_Count;
      end loop;
      return Next_Slot;
   end Next_Autosave_Slot;
   function Has_Committed_Autosave return Boolean is (Committed (Latest_Slot).Valid);
   function Latest_Autosave_Slot return Autosave_Slot_Index is (Latest_Slot);

   procedure Begin_Autosave
     (Slot : Autosave_Slot_Index; Tick : U64; Zone_Id : U32; Status : out I32)
   is
   begin
      if (Has_Committed_Autosave and then Slot = Latest_Slot)
        or else Pending (Slot).State = Slot_Pending
      then
         Status := Div_Err_Invalid;
         return;
      end if;
      Pending (Slot) := (False, Slot_Pending, 0, Tick, Zone_Id, Zero_Digest);
      Status := Div_Ok;
   end Begin_Autosave;

   procedure Commit_Autosave
     (Slot : Autosave_Slot_Index; Tick : U64; Zone_Id : U32;
      Digest : SHA256_Digest; Status : out I32)
   is
      Sequence : constant U64 := Committed (Latest_Slot).Sequence;
   begin
      if Pending (Slot).State /= Slot_Pending or else Pending (Slot).Tick /= Tick
        or else Pending (Slot).Zone_Id /= Zone_Id
      then
         Status := Div_Err_Invalid;
      elsif Sequence = U64'Last then
         Status := Div_Err_Bounds;
      else
         Committed (Slot) := (True, Slot_Committed, Sequence + 1, Tick, Zone_Id, Digest);
         Pending (Slot) := Empty_Meta;
         Latest_Slot := Slot;
         Next_Slot := (Slot + 1) mod Autosave_Slot_Count;
         Status := Div_Ok;
      end if;
   end Commit_Autosave;

   procedure Abort_Autosave (Slot : Autosave_Slot_Index) is
   begin
      Pending (Slot) := Empty_Meta;
   end Abort_Autosave;

   procedure Get_Autosave_Meta
     (Slot : Autosave_Slot_Index; Meta : out Autosave_Meta)
   is
   begin
      Meta := (if Pending (Slot).State = Slot_Pending then Pending (Slot)
               else Committed (Slot));
   end Get_Autosave_Meta;

   procedure Push_Script_Event (Evt : Script_Event; Status : out I32) is
   begin
      if Event_Count = Max_Script_Events then
         Status := Div_Err_Bounds;
      elsif Event_Count > 0 and then Evt.Tick < Events (Event_Count - 1).Tick then
         Status := Div_Err_Invalid;
      else
         Events (Event_Count) := Evt;
         Event_Count := Event_Count + 1;
         Status := Div_Ok;
      end if;
   end Push_Script_Event;

   function Script_Event_Count return Natural is (Event_Count);
   function Replay_Cursor_Position return Natural is (Replay_Cursor);

   procedure Reset_Replay_Cursor is
   begin
      Replay_Cursor := 0;
   end Reset_Replay_Cursor;

   procedure Peek_Next_Replay_Event (Found : out Boolean; Evt : out Script_Event) is
   begin
      Found := Replay_Cursor < Event_Count;
      Evt := (if Found then Events (Replay_Cursor) else Empty_Event);
   end Peek_Next_Replay_Event;

   procedure Pop_Replay_Event_For_Tick
     (Tick : U64; Found : out Boolean; Evt : out Script_Event)
   is
   begin
      Peek_Next_Replay_Event (Found, Evt);
      if Found and then Evt.Tick <= Tick then
         Replay_Cursor := Replay_Cursor + 1;
      else
         Found := False;
         Evt := Empty_Event;
      end if;
   end Pop_Replay_Event_For_Tick;

   procedure Set_Checkpoint_Interval (Interval_Ticks : U64; Status : out I32) is
   begin
      if Interval_Ticks = 0 then
         Status := Div_Err_Invalid;
      else
         Interval := Interval_Ticks;
         Status := Div_Ok;
      end if;
   end Set_Checkpoint_Interval;

   function Checkpoint_Interval return U64 is (Interval);
   function Should_Checkpoint (Tick : U64) return Boolean is (Tick mod Interval = 0);

   function Slot_At (Offset : Checkpoint_Count) return Checkpoint_Index is
     ((Oldest + Offset) mod Max_Checkpoints);

   function Find_Checkpoint (Tick : U64) return Checkpoint_Count is
   begin
      for Offset in 0 .. Used - 1 loop
         if Checkpoints (Slot_At (Offset)).Tick = Tick then
            return Offset;
         end if;
      end loop;
      return Used;
   end Find_Checkpoint;

   procedure Record_Checkpoint
     (Tick : U64; Local_Digest : SHA256_Digest; Status : out I32)
   is
      Offset : constant Checkpoint_Count := Find_Checkpoint (Tick);
   begin
      Checkpoints (Slot_At (Offset)) := (True, Tick, Local_Digest, False, False);
      if Offset = Used then
         if Used = Max_Checkpoints then
            Oldest := Slot_At (1);
         else
            Used := Used + 1;
         end if;
      end if;
      Status := Div_Ok;
   end Record_Checkpoint;

   procedure Compare_Peer_Hash
     (Tick : U64; Peer_Digest : SHA256_Digest; Matched : out Boolean;
      Status : out I32)
   is
      Offset : constant Checkpoint_Count := Find_Checkpoint (Tick);
      Difference : U8 := 0;
   begin
      if Offset = Used then
         Matched := False;
         Status := Div_Err_Invalid;
         return;
      end if;

      declare
         Point : Checkpoint_Record renames Checkpoints (Slot_At (Offset));
      begin
         for Index in SHA_Bytes'Range loop
            Difference := Difference or
              (Point.Local_Digest.Bytes (Index) xor Peer_Digest.Bytes (Index));
         end loop;
         Matched := Difference = 0;
         Point.Peer_Checked := True;
         Point.Matched := Matched;
         if Matched then
            Status := Div_Ok;
         else
            if not Divergence.Diverged or else Tick < Divergence.First_Divergent_Tick then
               Divergence := (True, True, Tick, Point.Local_Digest, Peer_Digest);
            end if;
            Status := Div_Err_Checksum;
         end if;
      end;
   end Compare_Peer_Hash;

   function Get_Divergence return Divergence_State is (Divergence);
   function Is_Simulation_Paused return Boolean is (Divergence.Simulation_Paused);

   procedure Clear_Divergence_After_Resync (Resync_Tick : U64) is
      Kept : Checkpoint_Count := 0;
   begin
      --  Compact in insertion order, including across the physical wrap.
      for Offset in 0 .. Used - 1 loop
         if Checkpoints (Slot_At (Offset)).Tick < Resync_Tick then
            Checkpoints (Slot_At (Kept)) := Checkpoints (Slot_At (Offset));
            Kept := Kept + 1;
         end if;
      end loop;
      Used := Kept;
      Divergence := In_Sync;
   end Clear_Divergence_After_Resync;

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

      --  All fields are whole big-endian SHA-256 words.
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

      procedure Put_64 (Value : U64) is
      begin
         Put (U32 (Shift_Right (Value, 32)));
         Put (U32'Mod (Value));
      end Put_64;

      procedure Put_Digest (Value : SHA256_Digest) is
         Word : U32 := 0;
      begin
         for Index in SHA_Bytes'Range loop
            Word := Shift_Left (Word, 8) or U32 (Value.Bytes (Index));
            if Index mod 4 = 3 then
               Put (Word);
               Word := 0;
            end if;
         end loop;
      end Put_Digest;

      procedure Put_Meta (Meta : Autosave_Meta) is
      begin
         Put (Boolean'Pos (Meta.Valid));
         Put (Autosave_State_Kind'Pos (Meta.State));
         Put_64 (Meta.Sequence);
         Put_64 (Meta.Tick);
         Put (Meta.Zone_Id);
         Put_Digest (Meta.Digest);
      end Put_Meta;
   begin
      Put (16#5250_4C59#);
      Put (U32 (Latest_Slot));
      Put (U32 (Next_Slot));
      for Slot in Autosave_Slot_Index loop
         Put_Meta (Committed (Slot));
         Put_Meta (Pending (Slot));
      end loop;

      Put (U32 (Event_Count));
      Put (U32 (Replay_Cursor));
      for Index in 0 .. Event_Count - 1 loop
         declare
            Evt : Script_Event renames Events (Index);
         begin
            Put_64 (Evt.Tick);
            Put (U32 (Evt.Player_Idx));
            Put (U32 (Evt.Action_Kind));
            Put (U32 (Evt.Active));
            Put (U32'Mod (Evt.Move_X));
            Put (U32'Mod (Evt.Move_Y));
            Put (Evt.Buttons);
            Put (U32'Mod (Evt.Target_X));
            Put (U32'Mod (Evt.Target_Y));
            Put (Evt.Target_Id);
         end;
      end loop;

      Put_64 (Interval);
      Put (U32 (Used));
      for Offset in 0 .. Used - 1 loop
         declare
            Point : Checkpoint_Record renames Checkpoints (Slot_At (Offset));
         begin
            Put (Boolean'Pos (Point.Valid));
            Put_64 (Point.Tick);
            Put_Digest (Point.Local_Digest);
            Put (Boolean'Pos (Point.Peer_Checked));
            Put (Boolean'Pos (Point.Matched));
         end;
      end loop;
      Put (Boolean'Pos (Divergence.Diverged));
      Put (Boolean'Pos (Divergence.Simulation_Paused));
      Put_64 (Divergence.First_Divergent_Tick);
      Put_Digest (Divergence.Local_Digest);
      Put_Digest (Divergence.Peer_Digest);

      Message_Bits := Ctx.Bits;
      Put (16#80000000#);
      while Ctx.Used /= 14 loop
         Put (0);
      end loop;
      Put_64 (Message_Bits);
      for Word of Ctx.Hash loop
         for Index in reverse 0 .. 3 loop
            Digest.Bytes (Cursor) := U8'Mod (Shift_Right (Word, Index * 8));
            Cursor := Cursor + 1;
         end loop;
      end loop;
   end Compute_Digest;
end Divinity.Replay;
