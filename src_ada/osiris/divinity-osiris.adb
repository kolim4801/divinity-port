with Interfaces; use Interfaces;

package body Divinity.Osiris is
   type Fact_Record is record
      Id, Arg0, Arg1 : U32;
      Active : Boolean;
   end record;

   type Goal_Record is record
      Id, Parent_Id : U32;
      State : Goal_State_Kind;
   end record;

   type Rule_Record is record
      Id, Cond_Fact_Id : U32;
      Action : Action_Kind;
      Target_Id, Arg0, Arg1 : U32;
   end record;

   Facts  : array (0 .. Max_Facts - 1) of Fact_Record;
   Rules  : array (0 .. Max_Rules - 1) of Rule_Record;
   Goals  : array (0 .. Max_Goals - 1) of Goal_Record;
   Events : array (0 .. Max_Events - 1) of Event_Record;

   Facts_Used   : Fact_Count_Range := 0;
   Rules_Used   : Rule_Count_Range := 0;
   Goals_Used   : Goal_Count_Range := 0;
   Events_Used  : Event_Count_Range := 0;
   Scan_Cursor  : Rule_Count_Range := 0;
   Tick_Counter : U64 := 0;
   Events_Dropped : U64 := 0;

   function Fact_Count return Natural is (Facts_Used);
   function Rule_Count return Natural is (Rules_Used);
   function Goal_Count return Natural is (Goals_Used);
   function Event_Count return Natural is (Events_Used);
   function Tick_Count return U64 is (Tick_Counter);
   function Dropped_Events return U64 is (Events_Dropped);

   procedure Reset is
   begin
      Facts_Used := 0;
      Rules_Used := 0;
      Goals_Used := 0;
      Events_Used := 0;
      Events_Dropped := 0;
      Scan_Cursor := 0;
      Tick_Counter := 0;
   end Reset;

   function Find_Fact (Fact_Id : U32) return Fact_Count_Range is
   begin
      for Index in 0 .. Facts_Used - 1 loop
         if Facts (Index).Id = Fact_Id then
            return Index;
         end if;
      end loop;
      return Facts_Used;
   end Find_Fact;

   function Has_Fact (Fact_Id : U32) return Boolean is
      Index : constant Fact_Count_Range := Find_Fact (Fact_Id);
   begin
      return Index < Facts_Used and then Facts (Index).Active;
   end Has_Fact;

   procedure Load_Fact
     (Fact_Id, Arg0, Arg1 : U32; Active : Boolean; Status : out I32)
   is
      Index : constant Fact_Count_Range := Find_Fact (Fact_Id);
   begin
      if Index = Max_Facts then
         Status := Div_Err_Bounds;
         return;
      end if;
      Facts (Index) := (Fact_Id, Arg0, Arg1, Active);
      if Index = Facts_Used then
         Facts_Used := Facts_Used + 1;
      end if;
      Status := Div_Ok;
   end Load_Fact;

   procedure Assert_Fact (Fact_Id, Arg0, Arg1 : U32; Status : out I32) is
   begin
      Load_Fact (Fact_Id, Arg0, Arg1, True, Status);
   end Assert_Fact;

   procedure Retract_Fact (Fact_Id : U32; Status : out I32) is
      Index : constant Fact_Count_Range := Find_Fact (Fact_Id);
   begin
      if Index < Facts_Used then
         Facts (Index).Active := False;
      end if;
      Status := Div_Ok;
   end Retract_Fact;

   function Find_Goal (Goal_Id : U32) return Goal_Count_Range is
   begin
      for Index in 0 .. Goals_Used - 1 loop
         if Goals (Index).Id = Goal_Id then
            return Index;
         end if;
      end loop;
      return Goals_Used;
   end Find_Goal;

   function Goal_State (Goal_Id : U32) return Goal_State_Kind is
      Index : constant Goal_Count_Range := Find_Goal (Goal_Id);
   begin
      return (if Index < Goals_Used then Goals (Index).State else Inactive);
   end Goal_State;

   procedure Register_Goal
     (Goal_Id, Parent_Id : U32; Initial_State : Goal_State_Kind; Status : out I32)
   is
   begin
      if Find_Goal (Goal_Id) < Goals_Used then
         Status := Div_Err_Duplicate;
      elsif Goals_Used = Max_Goals then
         Status := Div_Err_Bounds;
      else
         Goals (Goals_Used) := (Goal_Id, Parent_Id, Initial_State);
         Goals_Used := Goals_Used + 1;
         Status := Div_Ok;
      end if;
   end Register_Goal;

   procedure Complete_Goal (Goal_Id : U32; Status : out I32) is
      Index : constant Goal_Count_Range := Find_Goal (Goal_Id);
   begin
      if Index = Goals_Used then
         Status := Div_Err_Invalid;
      else
         Goals (Index).State := Completed;
         Status := Div_Ok;
      end if;
   end Complete_Goal;

   procedure Register_Rule
     (Rule_Id, Cond_Fact_Id : U32; Action : Action_Kind;
      Target_Id, Arg0, Arg1 : U32; Status : out I32)
   is
   begin
      if Action = Action_None then
         Status := Div_Err_Invalid;
         return;
      end if;
      for Index in 0 .. Rules_Used - 1 loop
         if Rules (Index).Id = Rule_Id then
            Status := Div_Err_Duplicate;
            return;
         end if;
      end loop;
      if Rules_Used = Max_Rules then
         Status := Div_Err_Bounds;
         return;
      end if;
      Rules (Rules_Used) := (Rule_Id, Cond_Fact_Id, Action, Target_Id, Arg0, Arg1);
      Rules_Used := Rules_Used + 1;
      Status := Div_Ok;
   end Register_Rule;

   procedure Queue_Event (Event_Id, Arg0, Arg1 : U32; Status : out I32) is
   begin
      if Events_Used = Max_Events then
         Status := Div_Err_Bounds;
         return;
      end if;
      Events (Events_Used) := (Event_Id, Arg0, Arg1, U32'Mod (Tick_Counter));
      Events_Used := Events_Used + 1;
      Status := Div_Ok;
   end Queue_Event;

   procedure Pop_Event (Found : out Boolean; Ev : out Event_Record) is
   begin
      Found := Events_Used > 0;
      Ev := (others => 0);
      if Found then
         Ev := Events (0);
         for Index in 1 .. Events_Used - 1 loop
            Events (Index - 1) := Events (Index);
         end loop;
         Events_Used := Events_Used - 1;
      end if;
   end Pop_Event;

   procedure Apply_Rule (Rule : Rule_Record)
     with Pre => Rule.Action /= Action_None
   is
      Status : I32;
   begin
      if not Has_Fact (Rule.Cond_Fact_Id) then
         return;
      end if;
      case Rule.Action is
         when Action_Assert_Fact =>
            Assert_Fact (Rule.Target_Id, Rule.Arg0, Rule.Arg1, Status);
         when Action_Retract_Fact =>
            Retract_Fact (Rule.Target_Id, Status);
         when Action_Complete_Goal =>
            Complete_Goal (Rule.Target_Id, Status);
         when Action_Emit_Event =>
            Queue_Event (Rule.Target_Id, Rule.Arg0, Rule.Arg1, Status);
            if Status = Div_Err_Bounds then
               Events_Dropped := Events_Dropped + 1;
            end if;
         when Action_None =>
            return;
      end case;
      --  A full arena or unknown goal leaves the action without effect.
      pragma Assert (Status in Div_Ok | Div_Err_Bounds | Div_Err_Invalid);
   end Apply_Rule;

   procedure Step_Rules
     (Work_Budget : Positive; Executed : out Natural; Budget_Hit : out Boolean)
   is
   begin
      Executed := 0;
      while Scan_Cursor < Rules_Used and Executed < Work_Budget loop
         Apply_Rule (Rules (Scan_Cursor));
         Scan_Cursor := Scan_Cursor + 1;
         Executed := Executed + 1;
      end loop;
      Budget_Hit := Scan_Cursor < Rules_Used;
      if not Budget_Hit then
         Scan_Cursor := 0;
         Tick_Counter := Tick_Counter + 1;
      end if;
   end Step_Rules;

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
   begin
      Put (16#4F534952#);  --  OSIR
      Put_64 (Tick_Counter);
      Put (U32 (Scan_Cursor));

      --  Prefix each sequence with its length and retain arena order.
      Put (U32 (Facts_Used));
      for Index in 0 .. Facts_Used - 1 loop
         Put (Facts (Index).Id);
         Put (Facts (Index).Arg0);
         Put (Facts (Index).Arg1);
         Put (Boolean'Pos (Facts (Index).Active));
      end loop;

      Put (U32 (Rules_Used));
      for Index in 0 .. Rules_Used - 1 loop
         Put (Rules (Index).Id);
         Put (Rules (Index).Cond_Fact_Id);
         Put (Action_Kind'Pos (Rules (Index).Action));
         Put (Rules (Index).Target_Id);
         Put (Rules (Index).Arg0);
         Put (Rules (Index).Arg1);
      end loop;

      Put (U32 (Goals_Used));
      for Index in 0 .. Goals_Used - 1 loop
         Put (Goals (Index).Id);
         Put (Goal_State_Kind'Pos (Goals (Index).State));
         Put (Goals (Index).Parent_Id);
      end loop;

      Put (U32 (Events_Used));
      Put_64 (Events_Dropped);
      for Index in 0 .. Events_Used - 1 loop
         Put (Events (Index).Id);
         Put (Events (Index).Arg0);
         Put (Events (Index).Arg1);
         Put (Events (Index).Tick);
      end loop;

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
end Divinity.Osiris;
