with Interfaces; use Interfaces;

package body Divinity.Coop is
   type Position_Record is record
      Zone : U32 := 0;
      X, Y : Q16_16 := 0;
   end record;

   type Player_Positions is array (Player_Id) of Position_Record;
   type Hotbar_Array is array (Hotbar_Index) of U32;
   type Bag_Array is array (Bag_Index) of Item_Slot;

   type Pyramid_Record is record
      Placed : Boolean := False;
      Position : Position_Record;
      Owner : Player_Id := P1;
   end record;

   type Pyramid_Array is array (Pyramid_Slot) of Pyramid_Record;

   subtype Story_Domain is Domain_Index range
     Domain_Main_Story_Flags .. Domain_Dialogue_Main;
   type Domain_Masks is array (Domain_Index) of U32;

   type Transition is record
      Domain : Domain_Index;
      Mask : U32;
      Tick : U64;
   end record;

   type Transition_Array is array (0 .. Max_Pending_Transitions - 1)
     of Transition;

   type Coop_Record is record
      Campaign : U32 := Campaign_DD1;
      Tick : U64 := 0;
      Positions : Player_Positions;
      P2_Present : Boolean := False;
      Archetype : U32 := P2_Archetype_Bound_Apprentice;
      Has_Joined : Boolean := False;
      Reconnects : U32 := 0;
      Hotbar : Hotbar_Array;
      Bag : Bag_Array;
      Split_Enabled : Boolean := False;
      Camera_Mode : Camera_Mode_Kind := Camera_Shared;
      Pyramids : Pyramid_Array;
      Story_Lock : Boolean := True;
      Masks : Domain_Masks;
      Pending : Transition_Array;
      Pending_Count : Natural range 0 .. Max_Pending_Transitions := 0;
   end record;

   State : Coop_Record := (Hotbar => [others => 0], Bag => [others => (Item_Id => 0, Quantity => 0, Flags => 0)], Masks => [Story_Domain => Owner_Mask_P1, others => Owner_Mask_Both], Pending => [others => (0, 0, 0)], others => <>);

   procedure Reset (Campaign_Id : U32 := Campaign_DD1) is
   begin
      State := (Campaign => Campaign_Id,
                Story_Lock => Campaign_Id = Campaign_DD1,
                Hotbar => [others => 0],
                Bag => [others => (Item_Id => 0, Quantity => 0, Flags => 0)],
                Masks => [Story_Domain => Owner_Mask_P1, others => Owner_Mask_Both],
                Pending => [others => (0, 0, 0)], others => <>);
      if not State.Story_Lock then
         State.Masks := [others => Owner_Mask_Both];
      end if;
   end Reset;

   procedure Drop_In_P2
     (Spawn_X_Q16, Spawn_Y_Q16 : Q16_16; Zone_Id : U32; Status : out I32)
   is
   begin
      if State.P2_Present then
         Status := Div_Err_Duplicate;
         return;
      end if;

      if State.Has_Joined and then State.Reconnects < U32'Last then
         State.Reconnects := State.Reconnects + 1;
      end if;
      State.Has_Joined := True;
      State.P2_Present := True;
      Set_Player_Position (P2, Zone_Id, Spawn_X_Q16, Spawn_Y_Q16);
      Status := Div_Ok;
   end Drop_In_P2;

   procedure Drop_Out_P2 (Status : out I32) is
   begin
      if not State.P2_Present then
         Status := Div_Err_Invalid;
         return;
      end if;

      State.P2_Present := False;
      State.Camera_Mode := Camera_Shared;
      for Domain in Domain_Index loop
         if (State.Masks (Domain) and Owner_Mask_P1) = 0 then
            State.Masks (Domain) := Owner_Mask_P1;
         end if;
      end loop;
      Status := Div_Ok;
   end Drop_Out_P2;

   function P2_Connected return Boolean is (State.P2_Present);
   function P2_Archetype return U32 is (State.Archetype);
   function P2_Reconnect_Count return U32 is (State.Reconnects);

   procedure Set_P2_Hotbar_Slot (Slot : Hotbar_Index; Value : U32) is
   begin
      State.Hotbar (Slot) := Value;
   end Set_P2_Hotbar_Slot;

   function Get_P2_Hotbar_Slot (Slot : Hotbar_Index) return U32 is
     (State.Hotbar (Slot));

   procedure Set_P2_Bag_Slot (Slot : Bag_Index; Item : Item_Slot) is
   begin
      State.Bag (Slot) := Item;
   end Set_P2_Bag_Slot;

   function Get_P2_Bag_Slot (Slot : Bag_Index) return Item_Slot is
     (State.Bag (Slot));

   procedure Set_Player_Position
     (Who : Player_Id; Zone_Id : U32; X_Q16, Y_Q16 : Q16_16)
   is
   begin
      State.Positions (Who) := (Zone_Id, X_Q16, Y_Q16);
   end Set_Player_Position;

   procedure Get_Player_Position
     (Who : Player_Id; Zone_Id : out U32; X_Q16, Y_Q16 : out Q16_16)
   is
      Position : Position_Record renames State.Positions (Who);
   begin
      Zone_Id := Position.Zone;
      X_Q16 := Position.X;
      Y_Q16 := Position.Y;
   end Get_Player_Position;

   procedure Set_Split_Screen_Enabled (Enabled : Boolean) is
   begin
      State.Split_Enabled := Enabled;
      if not Enabled then
         State.Camera_Mode := Camera_Shared;
      end if;
   end Set_Split_Screen_Enabled;

   function Split_Screen_Enabled return Boolean is (State.Split_Enabled);

   function Isqrt (Value : U64) return U64 is
      Remainder : U64 := Value;
      Root : U64 := 0;
      Bit : U64 := 2 ** 62;
   begin
      while Bit > Remainder loop
         Bit := Bit / 4;
      end loop;
      while Bit /= 0 loop
         if Remainder >= Root + Bit then
            Remainder := Remainder - (Root + Bit);
            Root := Root / 2 + Bit;
         else
            Root := Root / 2;
         end if;
         Bit := Bit / 4;
      end loop;
      return Root;
   end Isqrt;

   function Distance (A, B : Position_Record) return U64 is
      DX : constant U64 := U64 (abs (I64 (A.X) - I64 (B.X)));
      DY : constant U64 := U64 (abs (I64 (A.Y) - I64 (B.Y)));
      DX_Squared : constant U64 := DX * DX;
      DY_Squared : constant U64 := DY * DY;
      --  Each square is 0 or 1 modulo 4, so the quotients add exactly.
      Quarter_Sum : constant U64 := DX_Squared / 4 + DY_Squared / 4;
      Half_Root : constant U64 := Isqrt (Quarter_Sum);
      Odd_Quarter : constant U64 := Half_Root * (Half_Root + 1);
   begin
      --  Compare the odd candidate's square using its quotient and residue.
      return 2 * Half_Root +
        (if Odd_Quarter < Quarter_Sum
           or else (Odd_Quarter = Quarter_Sum and then (DX or DY) mod 2 = 1)
         then 1 else 0);
   end Distance;

   procedure Update_Camera (Cam : out Camera_State) is
      Host : Position_Record renames State.Positions (P1);
      Guest : Position_Record renames State.Positions (P2);
      Separation : U64 := 0;
      Center_X : Q16_16 := Host.X;
      Center_Y : Q16_16 := Host.Y;
      Zoom : Q16_16 := Default_Zoom_Q16;
      Mode : Camera_Mode_Kind := Camera_Shared;
   begin
      if State.P2_Present then
         Separation := Distance (Host, Guest);
         if State.Split_Enabled
           and then (Host.Zone /= Guest.Zone
                     or else Separation >= Split_Enter_Dist_Q16
                     or else (State.Camera_Mode = Camera_Split_Dynamic
                              and then Separation > Split_Exit_Dist_Q16))
         then
            Mode := Camera_Split_Dynamic;
         end if;

         if Host.Zone = Guest.Zone then
            Center_X := Q16_16 ((I64 (Host.X) + I64 (Guest.X)) / 2);
            Center_Y := Q16_16 ((I64 (Host.Y) + I64 (Guest.Y)) / 2);
            if Mode = Camera_Shared and then Separation > Zoom_Near_Dist_Q16 then
               Zoom := Q16_16 (U64'Max
                 (Min_Zoom_Q16, Default_Zoom_Q16 * Zoom_Near_Dist_Q16 / Separation));
            end if;
         elsif Mode = Camera_Shared then
            Zoom := Min_Zoom_Q16;
         end if;
      end if;

      State.Camera_Mode := Mode;
      Cam := (Mode => Mode, Center_X_Q16 => Center_X, Center_Y_Q16 => Center_Y,
              Zoom_Q16 => Zoom, P1_Cam_X_Q16 => Host.X, P1_Cam_Y_Q16 => Host.Y,
              P2_Cam_X_Q16 => (if State.P2_Present then Guest.X else Host.X),
              P2_Cam_Y_Q16 => (if State.P2_Present then Guest.Y else Host.Y),
              Separation_Q16 => Separation);
   end Update_Camera;

   procedure Place_Pyramid
     (Slot : Pyramid_Slot; Who : Player_Id; Zone_Id : U32;
      X_Q16, Y_Q16 : Q16_16; Status : out I32)
   is
   begin
      if Who = P2 and then not State.P2_Present then
         Status := Div_Err_Invalid;
      else
         State.Pyramids (Slot) := (True, (Zone_Id, X_Q16, Y_Q16), Who);
         Status := Div_Ok;
      end if;
   end Place_Pyramid;

   procedure Use_Pyramid
     (Who : Player_Id; Target_Slot : Pyramid_Slot; Status : out I32)
   is
      Target : Pyramid_Record renames State.Pyramids (Target_Slot);
   begin
      if not Target.Placed or else (Who = P2 and then not State.P2_Present) then
         Status := Div_Err_Invalid;
      else
         State.Positions (Who) := Target.Position;
         Status := Div_Ok;
      end if;
   end Use_Pyramid;

   procedure Get_Pyramid
     (Slot : Pyramid_Slot; Placed : out Boolean; Zone_Id : out U32;
      X_Q16, Y_Q16 : out Q16_16; Owner : out Player_Id)
   is
      Target : Pyramid_Record renames State.Pyramids (Slot);
   begin
      Placed := Target.Placed;
      Zone_Id := Target.Position.Zone;
      X_Q16 := Target.Position.X;
      Y_Q16 := Target.Position.Y;
      Owner := Target.Owner;
   end Get_Pyramid;

   procedure Warp_P2_To_P1 (Status : out I32) is
   begin
      if not State.P2_Present then
         Status := Div_Err_Invalid;
      else
         State.Positions (P2) := State.Positions (P1);
         Status := Div_Ok;
      end if;
   end Warp_P2_To_P1;

   procedure Set_Main_Story_Lock (Locked : Boolean) is
   begin
      State.Story_Lock := Locked;
      if Locked then
         for Domain in Story_Domain loop
            State.Masks (Domain) := Owner_Mask_P1;
         end loop;
      end if;
   end Set_Main_Story_Lock;

   function Main_Story_Locked return Boolean is (State.Story_Lock);

   function Valid_Mask (Domain : Domain_Index; Mask : U32) return Boolean is
     (Mask in 1 .. Owner_Mask_Both
      and then ((Mask and Owner_Mask_P1) /= 0 or else State.P2_Present)
      and then (not State.Story_Lock or else Domain not in Story_Domain
                or else Mask = Owner_Mask_P1));

   procedure Set_Campaign_Owner_Mask
     (Domain : Domain_Index; Mask : U32; Status : out I32)
   is
   begin
      if Valid_Mask (Domain, Mask) then
         State.Masks (Domain) := Mask;
         Status := Div_Ok;
      else
         Status := Div_Err_Invalid;
      end if;
   end Set_Campaign_Owner_Mask;

   function Get_Domain_Owner_Mask (Domain : Domain_Index) return U32 is
     (State.Masks (Domain));

   function Can_Player_Act_On_Domain
     (Who : Player_Id; Domain : Domain_Index; Is_Main_Story : Boolean)
      return Boolean
   is
      Player_Mask : constant U32 := (if Who = P1 then Owner_Mask_P1 else Owner_Mask_P2);
   begin
      return (Who = P1 or else (State.P2_Present
                                and then not (State.Story_Lock and Is_Main_Story)))
        and then (State.Masks (Domain) and Player_Mask) /= 0;
   end Can_Player_Act_On_Domain;

   procedure Request_Ownership_Transition
     (Domain : Domain_Index; New_Mask : U32; Effective_Tick : U64;
      Status : out I32)
   is
      Slot : Natural := State.Pending_Count;
   begin
      if Effective_Tick < State.Tick or else not Valid_Mask (Domain, New_Mask) then
         Status := Div_Err_Invalid;
         return;
      elsif Slot = Max_Pending_Transitions then
         Status := Div_Err_Bounds;
         return;
      end if;

      --  Keep tick order and preserve request order for equal ticks.
      while Slot > 0 and then State.Pending (Slot - 1).Tick > Effective_Tick loop
         State.Pending (Slot) := State.Pending (Slot - 1);
         Slot := Slot - 1;
      end loop;
      State.Pending (Slot) := (Domain, New_Mask, Effective_Tick);
      State.Pending_Count := State.Pending_Count + 1;
      Status := Div_Ok;
   end Request_Ownership_Transition;

   procedure Advance_Tick_Boundary (Tick : U64; Applied_Count : out Natural) is
      Due : Natural := 0;
   begin
      Applied_Count := 0;
      if Tick < State.Tick then
         return;
      end if;

      State.Tick := Tick;
      while Due < State.Pending_Count and then State.Pending (Due).Tick <= Tick loop
         declare
            Change : Transition renames State.Pending (Due);
         begin
            --  The story lock may have been enabled since this was queued.
            if Valid_Mask (Change.Domain, Change.Mask) then
               State.Masks (Change.Domain) := Change.Mask;
               Applied_Count := Applied_Count + 1;
            end if;
         end;
         Due := Due + 1;
      end loop;

      if Due /= 0 then
         for Index in Due .. State.Pending_Count - 1 loop
            State.Pending (Index - Due) := State.Pending (Index);
         end loop;
         State.Pending_Count := State.Pending_Count - Due;
      end if;
   end Advance_Tick_Boundary;

   function Current_Tick return U64 is (State.Tick);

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

      procedure Put_Position (Position : Position_Record) is
      begin
         Put (Position.Zone);
         Put (U32'Mod (Position.X));
         Put (U32'Mod (Position.Y));
      end Put_Position;
   begin
      Put (16#434F_4F50#);
      Put (State.Campaign);
      Put_64 (State.Tick);
      Put (1);  --  P1 is always connected.
      Put (Boolean'Pos (State.P2_Present));
      for Position of State.Positions loop
         Put_Position (Position);
      end loop;
      Put (State.Archetype);
      Put (Boolean'Pos (State.Has_Joined));
      Put (State.Reconnects);
      for Value of State.Hotbar loop
         Put (Value);
      end loop;
      for Item of State.Bag loop
         Put (Item.Item_Id);
         Put (U32 (Item.Quantity));
         Put (U32 (Item.Flags));
      end loop;
      Put (Boolean'Pos (State.Split_Enabled));
      Put (Camera_Mode_Kind'Pos (State.Camera_Mode));
      for Pyramid of State.Pyramids loop
         Put (Boolean'Pos (Pyramid.Placed));
         Put_Position (Pyramid.Position);
         Put (Player_Id'Pos (Pyramid.Owner));
      end loop;
      Put (Boolean'Pos (State.Story_Lock));
      for Mask of State.Masks loop
         Put (Mask);
      end loop;
      Put (U32 (State.Pending_Count));
      for Index in 0 .. State.Pending_Count - 1 loop
         Put (U32 (State.Pending (Index).Domain));
         Put (State.Pending (Index).Mask);
         Put_64 (State.Pending (Index).Tick);
      end loop;

      Message_Bits := Ctx.Bits;
      Put (16#8000_0000#);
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
end Divinity.Coop;
