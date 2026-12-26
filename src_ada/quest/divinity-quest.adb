with Interfaces; use Interfaces;

package body Divinity.Quest is
   type Flag_Record is record
      Id : U32;
      Value : Boolean;
   end record;

   type Quest_Record is record
      Id : U32;
      State : Quest_Status_Kind;
      Stage : Stage_Number;
      Owner : Owner_Role_Kind;
   end record;

   Flags : array (0 .. Max_Flags - 1) of Flag_Record;
   Quests : array (0 .. Max_Quests - 1) of Quest_Record;
   Flags_Used : Flag_Count_Range := 0;
   Quests_Used : Quest_Count_Range := 0;

   function Flag_Count return Natural is (Flags_Used);
   function Quest_Count return Natural is (Quests_Used);

   procedure Reset is
   begin
      Flags_Used := 0;
      Quests_Used := 0;
   end Reset;

   --  Each position is either the matching slot or the insertion point.
   function Flag_Position (Flag_Id : U32) return Flag_Count_Range is
      Low : Flag_Count_Range := 0;
      High : Flag_Count_Range := Flags_Used;
      Mid : Flag_Count_Range;
   begin
      while Low < High loop
         Mid := (Low + High) / 2;
         if Flags (Mid).Id < Flag_Id then
            Low := Mid + 1;
         else
            High := Mid;
         end if;
      end loop;
      return Low;
   end Flag_Position;

   function Get_Flag (Flag_Id : U32) return Boolean is
      Index : constant Flag_Count_Range := Flag_Position (Flag_Id);
   begin
      return Index < Flags_Used and then Flags (Index).Id = Flag_Id
        and then Flags (Index).Value;
   end Get_Flag;

   procedure Set_Flag (Flag_Id : U32; Value : Boolean; Status : out I32) is
      Index : constant Flag_Count_Range := Flag_Position (Flag_Id);
   begin
      if Index < Flags_Used and then Flags (Index).Id = Flag_Id then
         Flags (Index).Value := Value;
      elsif Flags_Used = Max_Flags then
         Status := Div_Err_Bounds;
         return;
      else
         for Slot in reverse Index + 1 .. Flags_Used loop
            Flags (Slot) := Flags (Slot - 1);
         end loop;
         Flags (Index) := (Flag_Id, Value);
         Flags_Used := Flags_Used + 1;
      end if;
      Status := Div_Ok;
   end Set_Flag;

   function Quest_Position (Quest_Id : U32) return Quest_Count_Range is
      Low : Quest_Count_Range := 0;
      High : Quest_Count_Range := Quests_Used;
      Mid : Quest_Count_Range;
   begin
      while Low < High loop
         Mid := (Low + High) / 2;
         if Quests (Mid).Id < Quest_Id then
            Low := Mid + 1;
         else
            High := Mid;
         end if;
      end loop;
      return Low;
   end Quest_Position;

   function Find_Quest (Quest_Id : U32) return Quest_Count_Range is
      Index : constant Quest_Count_Range := Quest_Position (Quest_Id);
   begin
      return (if Index < Quests_Used and then Quests (Index).Id = Quest_Id
              then Index else Quests_Used);
   end Find_Quest;

   function Quest_Status (Quest_Id : U32) return Quest_Status_Kind is
      Index : constant Quest_Count_Range := Find_Quest (Quest_Id);
   begin
      return (if Index < Quests_Used then Quests (Index).State else Quest_Unknown);
   end Quest_Status;

   function Quest_Stage (Quest_Id : U32) return Stage_Number is
      Index : constant Quest_Count_Range := Find_Quest (Quest_Id);
   begin
      return (if Index < Quests_Used then Quests (Index).Stage else 0);
   end Quest_Stage;

   function Quest_Owner (Quest_Id : U32) return Owner_Role_Kind is
      Index : constant Quest_Count_Range := Find_Quest (Quest_Id);
   begin
      return (if Index < Quests_Used then Quests (Index).Owner else Role_None);
   end Quest_Owner;

   procedure Insert_Quest (Index : Quest_Count_Range; Item : Quest_Record)
     with Pre => Index <= Quests_Used and Quests_Used < Max_Quests
   is
   begin
      for Slot in reverse Index + 1 .. Quests_Used loop
         Quests (Slot) := Quests (Slot - 1);
      end loop;
      Quests (Index) := Item;
      Quests_Used := Quests_Used + 1;
   end Insert_Quest;

   procedure Open_Quest
     (Quest_Id : U32; Initial_Stage : Stage_Number;
      Owner : Owner_Role_Kind; Status : out I32)
   is
      Index : constant Quest_Count_Range := Quest_Position (Quest_Id);
   begin
      if Quest_Id = 0 then
         Status := Div_Err_Invalid;
      elsif Index < Quests_Used and then Quests (Index).Id = Quest_Id then
         Status := Div_Err_Duplicate;
      elsif Quests_Used = Max_Quests then
         Status := Div_Err_Bounds;
      else
         Insert_Quest (Index, (Quest_Id, Quest_Open, Initial_Stage, Owner));
         Status := Div_Ok;
      end if;
   end Open_Quest;

   procedure Advance_Quest_Stage
     (Quest_Id : U32; New_Stage : Stage_Number; Status : out I32)
   is
      Index : constant Quest_Count_Range := Find_Quest (Quest_Id);
   begin
      if Index = Quests_Used or else Quests (Index).State /= Quest_Open
        or else New_Stage < Quests (Index).Stage
      then
         Status := Div_Err_Invalid;
      else
         Quests (Index).Stage := New_Stage;
         Status := Div_Ok;
      end if;
   end Advance_Quest_Stage;

   procedure Complete_Quest (Quest_Id : U32; Status : out I32) is
      Index : constant Quest_Count_Range := Find_Quest (Quest_Id);
   begin
      if Index = Quests_Used then
         Status := Div_Err_Invalid;
      else
         Quests (Index).State := Quest_Completed;
         Status := Div_Ok;
      end if;
   end Complete_Quest;

   procedure Set_Owner_Role
     (Quest_Id : U32; Owner : Owner_Role_Kind; Status : out I32)
   is
      Index : constant Quest_Count_Range := Find_Quest (Quest_Id);
   begin
      if Index = Quests_Used then
         Status := Div_Err_Invalid;
      else
         Quests (Index).Owner := Owner;
         Status := Div_Ok;
      end if;
   end Set_Owner_Role;

   function Evaluate_Branch
     (Quest_Id : U32; Min_Stage : Stage_Number; Flag_Id : U32;
      Expected_Flag : Boolean; Actor_Role : Owner_Role_Kind) return Boolean
   is
      Index : Quest_Count_Range;
   begin
      if Get_Flag (Flag_Id) /= Expected_Flag then
         return False;
      elsif Quest_Id = 0 then
         return True;
      end if;
      Index := Find_Quest (Quest_Id);
      return Index < Quests_Used and then Quests (Index).Stage >= Min_Stage
        and then Quests (Index).Owner in Role_None | Role_Party_Shared | Actor_Role;
   end Evaluate_Branch;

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
      --  QSTS, then count-prefixed tables in ascending unsigned ID order.
      Put (16#51535453#);
      Put (U32 (Flags_Used));
      for Index in 0 .. Flags_Used - 1 loop
         Put (Flags (Index).Id);
         Put (Boolean'Pos (Flags (Index).Value));
      end loop;
      Put (U32 (Quests_Used));
      for Index in 0 .. Quests_Used - 1 loop
         Put (Quests (Index).Id);
         Put (Quest_Status_Kind'Pos (Quests (Index).State));
         Put (U32 (Quests (Index).Stage));
         Put (Owner_Role_Kind'Pos (Quests (Index).Owner));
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
end Divinity.Quest;
