with Interfaces; use Interfaces;

package body Divinity.Randomizer is
   type Node_Array is array (Valid_Node_Id) of Graph_Node;
   type Edge_Array is array (Valid_Edge_Id) of Graph_Edge;
   type Placement_Array is array (Valid_Placement_Id) of Placement;
   type Arena is record
      Seed : U64 := 0;
      Committed : Boolean := False;
      Spawn : Node_Id := 0;
      Nodes : Node_Array;
      Edges : Edge_Array;
      Placements : Placement_Array;
   end record;
   State, Scratch, Probe : Arena;

   procedure Reset is
   begin
      State := (others => <>);
   end Reset;

   procedure Add_Node
     (Id : Valid_Node_Id; Kind : Node_Kind; Required : Boolean; Status : out I32)
   is
   begin
      State.Nodes (Id) := (Kind, Required, True);
      State.Committed := False;
      Status := Div_Ok;
   end Add_Node;

   procedure Set_Spawn_Node (Id : Valid_Node_Id; Status : out I32) is
   begin
      if not State.Nodes (Id).Active then
         Status := Div_Err_Invalid;
         return;
      end if;
      State.Spawn := Id;
      State.Committed := False;
      Status := Div_Ok;
   end Set_Spawn_Node;

   procedure Add_Edge
     (Id : Valid_Edge_Id; From_Node, To_Node : Valid_Node_Id;
      Required_Key : Key_Id; Bidirectional : Boolean; Status : out I32)
   is
   begin
      if not State.Nodes (From_Node).Active or else not State.Nodes (To_Node).Active then
         Status := Div_Err_Invalid;
         return;
      end if;
      State.Edges (Id) := (From_Node, To_Node, Required_Key, Bidirectional, True);
      State.Committed := False;
      Status := Div_Ok;
   end Add_Edge;

   procedure Add_Placement
     (Id : Valid_Placement_Id; Kind : Placement_Kind; Node_Ref : Valid_Node_Id;
      Item_Id : U32; Key_Ref : Key_Id; Progression_Critical : Boolean; Status : out I32)
   is
   begin
      if not State.Nodes (Node_Ref).Active then
         Status := Div_Err_Invalid;
         return;
      end if;
      State.Placements (Id) :=
        (Kind, Node_Ref, Node_Ref, Item_Id, Key_Ref, Progression_Critical, True);
      State.Committed := False;
      Status := Div_Ok;
   end Add_Placement;

   procedure Load_Default_Campaign_Graph is
      Status : I32;
      procedure Link (Id : Valid_Edge_Id; Source, Target : Valid_Node_Id; Key : Key_Id := 0) is
      begin
         Add_Edge (Id, Source, Target, Key, True, Status);
         pragma Assert (Status = Div_Ok);
      end Link;

      procedure Place
        (Id : Valid_Placement_Id; Kind : Placement_Kind; Node : Valid_Node_Id;
         Key : Key_Id := 0)
      is
      begin
         Add_Placement (Id, Kind, Node, U32 (Id), Key, Key /= 0, Status);
         pragma Assert (Status = Div_Ok);
      end Place;
   begin
      Reset;
      State.Spawn := 1;
      State.Nodes (1) := (Node_Spawn, True, True);
      State.Nodes (2) := (Node_Room, True, True);
      State.Nodes (3) := (Node_Room, False, True);
      State.Nodes (4 .. 5) := [others => (Node_Treasure, False, True)];
      State.Nodes (6) := (Node_Shrine, False, True);
      State.Nodes (7) := (Node_Encounter, True, True);
      State.Nodes (8) := (Node_Encounter, False, True);
      State.Nodes (9) := (Node_Room, True, True);
      State.Nodes (10) := (Node_Treasure, False, True);
      State.Nodes (11) := (Node_Boss, True, True);
      State.Nodes (12) := (Node_Exit, True, True);

      Link (1, 1, 2);
      Link (2, 2, 3);
      Link (3, 2, 4);
      Link (4, 3, 5);
      Link (5, 3, 6);
      Link (6, 2, 7);
      Link (7, 7, 8);
      Link (8, 6, 8);
      Link (9, 8, 9);
      Link (10, 3, 10, 1);
      Link (11, 9, 11, 2);
      Link (12, 11, 12);

      Place (1, Place_Key, 7, 1);
      Place (2, Place_Key, 8, 2);
      Place (3, Place_Gate, 9, 2);
      Place (4, Place_Gate, 11, 2);
      Place (5, Place_Loot, 2);
      Place (6, Place_Enemy, 3);
      Place (7, Place_Chest, 4);
      Place (8, Place_Chest, 5);
      Place (9, Place_Shrine, 6);
      Place (10, Place_Enemy, 7);
      Place (11, Place_Enemy, 8);
      Place (12, Place_Loot, 9);
      Place (13, Place_Chest, 10);
   end Load_Default_Campaign_Graph;

   function Is_Fixed (Item : Placement) return Boolean is
     (Item.Progression_Critical or else Item.Kind in Place_Key | Place_Gate);

   type Node_List is array (Valid_Node_Id) of Valid_Node_Id;

   type Node_Flags is array (Node_Id) of Boolean;
   subtype Key_Set is Natural range 0 .. 2 ** Max_Keys - 1;
   function Node_Bit (Id : Valid_Node_Id) return U32 is
     (Shift_Left (U32 (1), Id - 1));

   function Popcount_32 (V : U32) return Natural is
      Value : U32 := V;
      Count : Natural := 0;
   begin
      for Bit in 1 .. 32 loop
         if (Value and 1) /= 0 then
            Count := Count + 1;
         end if;
         Value := Shift_Right (Value, 1);
      end loop;
      return Count;
   end Popcount_32;

   function First_Node (Mask : U32) return Node_Id is
   begin
      for Id in Valid_Node_Id loop
         if (Mask and Node_Bit (Id)) /= 0 then
            return Id;
         end if;
      end loop;
      return 0;
   end First_Node;

   type Node_Mask_Per_Key is array (Key_Set) of U32;
   type Node_Key_Array is array (Valid_Node_Id) of Key_Set;
   type Key_Node_Mask is array (Key_Set, Valid_Node_Id) of U32;
   type Key_Node_Rep is array (Key_Set, Valid_Node_Id) of Node_Id;
   subtype Fail_Slot is Natural range 1 .. 8;
   type Fail_Mask_Table is array (Key_Set, Valid_Node_Id, Fail_Slot) of U32;
   type Fail_Count_Table is array (Key_Set, Valid_Node_Id) of Natural range 0 .. 8;
   type Fail_Next_Table is array (Key_Set, Valid_Node_Id) of Fail_Slot;
   Hash_Size : constant := 8192;
   subtype Hash_Slot is Natural range 0 .. Hash_Size - 1;
   type Fail_Hash_Table is array (Hash_Slot) of U64;
   type Layer_Matrix is array (Valid_Node_Id) of U32;
   type Search_State is record
      Node : Valid_Node_Id;
      Keys : Key_Set;
   end record;
   type Search_Queue is array (Positive range 1 .. Max_Nodes * 2 ** Max_Keys)
     of Search_State;
   Max_DFS_Frames : constant := Max_Nodes * (Max_Keys + 1);
   type DFS_Frame is record
      Rep         : Valid_Node_Id := 1;
      Keys        : Key_Set := 0;
      Covered     : U32 := 0;
      Out_Targets : U32 := 0;
      Dst_Idx     : Positive range 1 .. Max_Nodes + 1 := 1;
      Gain_Pass   : Boolean := True;
   end record;
   type DFS_Stack is array (Positive range 1 .. Max_DFS_Frames) of DFS_Frame;
   type Work_Buffer is record
      Seen : Node_Mask_Per_Key;
      Valid : Node_Mask_Per_Key;
      Future_Req : Key_Node_Mask;
      SCC_Members : Key_Node_Mask;
      SCC_Rep : Key_Node_Rep;
      Failed_Masks : Fail_Mask_Table;
      Failed_Count : Fail_Count_Table;
      Fail_Next : Fail_Next_Table;
      Fail_Hash : Fail_Hash_Table;
      Queue : Search_Queue;
      Stack : DFS_Stack;
   end record;
   --  Static scratch arena owned exclusively by the single simulation thread
   --  (gnat.adc forbids tasking/protected types/allocators; kept off-stack to
   --  fit constrained thread stacks on Win64, macOS, and aarch64).
   Work : Work_Buffer;

   function Fail_Tag (Keys : Key_Set; Rep : Valid_Node_Id; Cov : U32) return U64 is
     (Shift_Left (U64 (Keys), 40) or Shift_Left (U64 (Rep), 32) or U64 (Cov));

   function Fail_Bucket (Keys : Key_Set; Rep : Valid_Node_Id; Cov : U32) return Hash_Slot is
     (Hash_Slot (((U64 (Keys) * 2654435761)
                  xor (U64 (Rep) * 40503)
                  xor (U64 (Cov) * 16#9E3779B9#)) mod U64 (Hash_Size)));

   procedure Check_Reachable
     (A : Arena; Reachable : out Boolean; Visited_Count : out Natural;
      Unreachable_Node : out Node_Id; Visited : out Node_Flags)
   is
      Node_Key_Mask : Node_Key_Array := [others => 0];
      Head : Positive := 1;
      Tail : Natural := 0;
      Required_Mask : U32 := 0;
      Has_Exit : Boolean := False;
      Any_Exit_Visited : Boolean := False;
      First_Exit : Node_Id := 0;

      function Unlocked (E : Graph_Edge; Keys : Key_Set) return Boolean is
        (E.Active and then
           (E.Required_Key = 0 or else
              (U16 (Keys) and Shift_Left (U16 (1), E.Required_Key - 1)) /= 0));

      function Compute_Out_Targets (Keys : Key_Set; Rep : Valid_Node_Id) return U32 is
         Targets : U32 := 0;
         procedure Consider (Src, Dst : Valid_Node_Id) is
            K_Next : Key_Set;
         begin
            if (Work.SCC_Members (Keys, Rep) and Node_Bit (Src)) /= 0 then
               K_Next := Key_Set (U16 (Keys) or U16 (Node_Key_Mask (Dst)));
               if (Work.Valid (K_Next) and Node_Bit (Dst)) /= 0
                 and then not (K_Next = Keys and then Work.SCC_Rep (K_Next, Dst) = Rep)
               then
                  Targets := Targets or Node_Bit (Dst);
               end if;
            end if;
         end Consider;
      begin
         for E of A.Edges loop
            if Unlocked (E, Keys) then
               Consider (E.From_Node, E.To_Node);
               if E.Bidirectional then
                  Consider (E.To_Node, E.From_Node);
               end if;
            end if;
         end loop;
         return Targets;
      end Compute_Out_Targets;

      procedure Visit (Id : Valid_Node_Id; Keys : Key_Set) is
         K_Next : Key_Set;
      begin
         if A.Nodes (Id).Active then
            K_Next := Key_Set (U16 (Keys) or U16 (Node_Key_Mask (Id)));
            if (Work.Seen (K_Next) and Node_Bit (Id)) = 0 then
               Work.Seen (K_Next) := Work.Seen (K_Next) or Node_Bit (Id);
               Visited (Id) := True;
               Tail := Tail + 1;
               Work.Queue (Tail) := (Id, K_Next);
            end if;
         end if;
      end Visit;

      procedure Build_Reach
        (K : Key_Set; Nodes : U32; Reach : out Layer_Matrix)
      is
         procedure Add_Arc (Src, Dst : Valid_Node_Id) is
         begin
            if (Nodes and Node_Bit (Src)) /= 0
              and then (Nodes and Node_Bit (Dst)) /= 0
              and then (U16 (Node_Key_Mask (Dst)) and not U16 (K)) = 0
            then
               Reach (Src) := Reach (Src) or Node_Bit (Dst);
            end if;
         end Add_Arc;
      begin
         Reach := [others => 0];
         for U in Valid_Node_Id loop
            if (Nodes and Node_Bit (U)) /= 0 then
               Reach (U) := Node_Bit (U);
            end if;
         end loop;
         for E of A.Edges loop
            if Unlocked (E, K) then
               Add_Arc (E.From_Node, E.To_Node);
               if E.Bidirectional then
                  Add_Arc (E.To_Node, E.From_Node);
               end if;
            end if;
         end loop;
         for Mid in Valid_Node_Id loop
            if (Nodes and Node_Bit (Mid)) /= 0 then
               for U in Valid_Node_Id loop
                  if (Nodes and Node_Bit (U)) /= 0
                    and then (Reach (U) and Node_Bit (Mid)) /= 0
                  then
                     Reach (U) := Reach (U) or Reach (Mid);
                  end if;
               end loop;
            end if;
         end loop;
      end Build_Reach;
   begin
      Reachable := False;
      Visited_Count := 0;
      Unreachable_Node := 0;
      Visited := [others => False];
      Work.Seen := [others => 0];
      Work.Valid := [others => 0];
      Work.Failed_Count := [others => [others => 0]];
      Work.Fail_Next := [others => [others => 1]];
      Work.Fail_Hash := [others => 0];
      if A.Spawn = 0 or else not A.Nodes (A.Spawn).Active then
         return;
      end if;

      for Item of A.Placements loop
         if Item.Active and then Item.Kind = Place_Key and then Item.Key_Ref > 0 then
            Node_Key_Mask (Item.Node_Ref) := Key_Set
              (U16 (Node_Key_Mask (Item.Node_Ref)) or
                 Shift_Left (U16 (1), Item.Key_Ref - 1));
         end if;
      end loop;
      Visit (A.Spawn, Node_Key_Mask (A.Spawn));
      while Head <= Tail loop
         declare
            Current : constant Valid_Node_Id := Work.Queue (Head).Node;
            Keys : constant Key_Set := Work.Queue (Head).Keys;
         begin
            Head := Head + 1;
            for E of A.Edges loop
               if Unlocked (E, Keys) then
                  if E.From_Node = Current then
                     Visit (E.To_Node, Keys);
                  elsif E.Bidirectional and then E.To_Node = Current then
                     Visit (E.From_Node, Keys);
                  end if;
               end if;
            end loop;
         end;
      end loop;
      for Id in Valid_Node_Id loop
         if Visited (Id) then
            Visited_Count := Visited_Count + 1;
         end if;
      end loop;
      for Id in Valid_Node_Id loop
         if A.Nodes (Id).Active then
            if A.Nodes (Id).Kind = Node_Exit then
               Has_Exit := True;
               if First_Exit = 0 then
                  First_Exit := Id;
               end if;
               if Visited (Id) then
                  Any_Exit_Visited := True;
               end if;
            end if;
            if A.Nodes (Id).Required_For_Progression
              or else A.Nodes (Id).Kind = Node_Boss
            then
               Required_Mask := Required_Mask or Node_Bit (Id);
            end if;
         end if;
      end loop;
      for Item of A.Placements loop
         if Item.Active and then Item.Progression_Critical then
            Required_Mask := Required_Mask or Node_Bit (Item.Node_Ref);
         end if;
      end loop;
      for Id in Valid_Node_Id loop
         if (Required_Mask and Node_Bit (Id)) /= 0 and then not Visited (Id) then
            Unreachable_Node := Id;
            return;
         end if;
      end loop;
      if Has_Exit and then not Any_Exit_Visited then
         Unreachable_Node := First_Exit;
         return;
      end if;

      for K in reverse Key_Set loop
         if Work.Seen (K) /= 0 then
            declare
               Layer_Reach, Valid_Reach : Layer_Matrix;
               Seed_Valid : U32 := 0;
               procedure Add_Seed (Src, Dst : Valid_Node_Id) is
                  K_Next : constant Key_Set :=
                    Key_Set (U16 (K) or U16 (Node_Key_Mask (Dst)));
               begin
                  if (Work.Seen (K) and Node_Bit (Src)) /= 0
                    and then K_Next > K
                    and then (Work.Valid (K_Next) and Node_Bit (Dst)) /= 0
                  then
                     Seed_Valid := Seed_Valid or Node_Bit (Src);
                  end if;
               end Add_Seed;
            begin
               Build_Reach (K, Work.Seen (K), Layer_Reach);
               for U in Valid_Node_Id loop
                  if (Work.Seen (K) and Node_Bit (U)) /= 0
                    and then (not Has_Exit or else A.Nodes (U).Kind = Node_Exit)
                  then
                     Seed_Valid := Seed_Valid or Node_Bit (U);
                  end if;
               end loop;
               for E of A.Edges loop
                  if Unlocked (E, K) then
                     Add_Seed (E.From_Node, E.To_Node);
                     if E.Bidirectional then
                        Add_Seed (E.To_Node, E.From_Node);
                     end if;
                  end if;
               end loop;
               for U in Valid_Node_Id loop
                  if (Work.Seen (K) and Node_Bit (U)) /= 0
                    and then (Layer_Reach (U) and Seed_Valid) /= 0
                  then
                     Work.Valid (K) := Work.Valid (K) or Node_Bit (U);
                  end if;
               end loop;
               if Work.Valid (K) /= 0 then
                  Build_Reach (K, Work.Valid (K), Valid_Reach);
                  for U in Valid_Node_Id loop
                     if (Work.Valid (K) and Node_Bit (U)) /= 0 then
                        declare
                           Members : U32 := 0;
                           Fut : U32 := Required_Mask and Valid_Reach (U);
                           procedure Add_Future (Src, Dst : Valid_Node_Id) is
                              K_Next : constant Key_Set :=
                                Key_Set (U16 (K) or U16 (Node_Key_Mask (Dst)));
                           begin
                              if (Valid_Reach (U) and Node_Bit (Src)) /= 0
                                and then K_Next > K
                                and then (Work.Valid (K_Next) and Node_Bit (Dst)) /= 0
                              then
                                 Fut := Fut or Work.Future_Req (K_Next, Dst);
                              end if;
                           end Add_Future;
                        begin
                           for V in Valid_Node_Id loop
                              if (Valid_Reach (U) and Node_Bit (V)) /= 0
                                and then (Valid_Reach (V) and Node_Bit (U)) /= 0
                              then
                                 Members := Members or Node_Bit (V);
                              end if;
                           end loop;
                           Work.SCC_Members (K, U) := Members;
                           Work.SCC_Rep (K, U) := First_Node (Members);
                           for E of A.Edges loop
                              if Unlocked (E, K) then
                                 Add_Future (E.From_Node, E.To_Node);
                                 if E.Bidirectional then
                                    Add_Future (E.To_Node, E.From_Node);
                                 end if;
                              end if;
                           end loop;
                           Work.Future_Req (K, U) := Fut;
                        end;
                     end if;
                  end loop;
               end if;
            end;
         end if;
      end loop;

      declare
         K0 : constant Key_Set := Node_Key_Mask (A.Spawn);
      begin
         if (Work.Valid (K0) and Node_Bit (A.Spawn)) = 0 then
            Unreachable_Node := First_Node (Required_Mask);
            if Unreachable_Node = 0 then
               Unreachable_Node := A.Spawn;
            end if;
            return;
         end if;
         if (Work.Future_Req (K0, A.Spawn) and Required_Mask) /= Required_Mask then
            Unreachable_Node := First_Node
              (Required_Mask and not Work.Future_Req (K0, A.Spawn));
            if Unreachable_Node = 0 then
               Unreachable_Node := A.Spawn;
            end if;
            return;
         end if;
         declare
            Rep0 : constant Valid_Node_Id := Work.SCC_Rep (K0, A.Spawn);
            Covered0 : constant U32 := Required_Mask and Work.SCC_Members (K0, Rep0);
            Best_Covered : U32 := Covered0;
            Best_Pop : Natural := Popcount_32 (Covered0);
            Top : Natural range 0 .. Max_DFS_Frames := 1;
         begin
            if Covered0 = Required_Mask then
               Reachable := True;
               return;
            end if;
            Work.Stack (1) := (Rep0, K0, Covered0, Compute_Out_Targets (K0, Rep0), 1, True);
            while Top > 0 loop
               declare
                  Frame : DFS_Frame renames Work.Stack (Top);
               begin
                  if Frame.Dst_Idx > Max_Nodes then
                     if Frame.Gain_Pass then
                        Frame.Gain_Pass := False;
                        Frame.Dst_Idx := 1;
                     else
                        declare
                           Tag : constant U64 := Fail_Tag (Frame.Keys, Frame.Rep, Frame.Covered);
                           H1 : constant Hash_Slot := Fail_Bucket (Frame.Keys, Frame.Rep, Frame.Covered);
                           H2 : constant Hash_Slot := (H1 + 1) mod Hash_Size;
                           Cnt : Natural renames Work.Failed_Count (Frame.Keys, Frame.Rep);
                           Slot : Natural range 0 .. 8 := 0;
                        begin
                           if Work.Fail_Hash (H1) = 0 or else Work.Fail_Hash (H1) = Tag then
                              Work.Fail_Hash (H1) := Tag;
                           elsif Work.Fail_Hash (H2) = 0 or else Work.Fail_Hash (H2) = Tag then
                              Work.Fail_Hash (H2) := Tag;
                           else
                              Work.Fail_Hash (H1) := Tag;
                           end if;
                           for S in 1 .. Cnt loop
                              if (Work.Failed_Masks (Frame.Keys, Frame.Rep, S)
                                  and not Frame.Covered) = 0
                              then
                                 Slot := S;
                                 exit;
                              end if;
                           end loop;
                           if Slot = 0 then
                              if Cnt < 8 then
                                 Cnt := Cnt + 1;
                                 Slot := Cnt;
                              else
                                 Slot := Work.Fail_Next (Frame.Keys, Frame.Rep);
                                 Work.Fail_Next (Frame.Keys, Frame.Rep) :=
                                   (if Slot = 8 then 1 else Slot + 1);
                              end if;
                           end if;
                           Work.Failed_Masks (Frame.Keys, Frame.Rep, Slot) := Frame.Covered;
                        end;
                        Top := Top - 1;
                     end if;
                  else
                     declare
                        Dst : constant Valid_Node_Id := Frame.Dst_Idx;
                     begin
                        Frame.Dst_Idx := Dst + 1;
                        if (Frame.Out_Targets and Node_Bit (Dst)) /= 0 then
                           declare
                              K_Next : constant Key_Set :=
                                Key_Set (U16 (Frame.Keys) or U16 (Node_Key_Mask (Dst)));
                              Rep_Next : constant Valid_Node_Id := Work.SCC_Rep (K_Next, Dst);
                              Next_Cov : constant U32 := Frame.Covered or
                                (Required_Mask and Work.SCC_Members (K_Next, Rep_Next));
                              Is_Gain : constant Boolean := (Next_Cov and not Frame.Covered) /= 0;
                              Pruned : Boolean := False;
                           begin
                              if Is_Gain = Frame.Gain_Pass then
                                 for Other in Dst .. Max_Nodes loop
                                    if (Frame.Out_Targets and Node_Bit (Other)) /= 0 then
                                       declare
                                          K_Other : constant Key_Set :=
                                            Key_Set (U16 (Frame.Keys) or U16 (Node_Key_Mask (Other)));
                                       begin
                                          if K_Other = K_Next
                                            and then Work.SCC_Rep (K_Next, Other) = Rep_Next
                                          then
                                             Frame.Out_Targets := Frame.Out_Targets and not Node_Bit (Other);
                                          end if;
                                       end;
                                    end if;
                                 end loop;
                                 if Next_Cov = Required_Mask then
                                    Reachable := True;
                                    return;
                                 end if;
                                 if ((Next_Cov or Work.Future_Req (K_Next, Rep_Next))
                                     and Required_Mask) /= Required_Mask
                                 then
                                    Pruned := True;
                                 end if;
                                 if not Pruned then
                                    declare
                                       Tag : constant U64 := Fail_Tag (K_Next, Rep_Next, Next_Cov);
                                       H1 : constant Hash_Slot := Fail_Bucket (K_Next, Rep_Next, Next_Cov);
                                       H2 : constant Hash_Slot := (H1 + 1) mod Hash_Size;
                                    begin
                                       if Work.Fail_Hash (H1) = Tag or else Work.Fail_Hash (H2) = Tag then
                                          Pruned := True;
                                       end if;
                                    end;
                                 end if;
                                 if not Pruned then
                                    for S in 1 .. Work.Failed_Count (K_Next, Rep_Next) loop
                                       if (Next_Cov and not Work.Failed_Masks (K_Next, Rep_Next, S)) = 0 then
                                          Pruned := True;
                                          exit;
                                       end if;
                                    end loop;
                                 end if;
                                 if not Pruned then
                                    if Popcount_32 (Next_Cov) > Best_Pop then
                                       Best_Covered := Next_Cov;
                                       Best_Pop := Popcount_32 (Next_Cov);
                                    end if;
                                    pragma Assert (Top < Max_DFS_Frames);
                                    Top := Top + 1;
                                    Work.Stack (Top) :=
                                      (Rep_Next, K_Next, Next_Cov,
                                       Compute_Out_Targets (K_Next, Rep_Next), 1, True);
                                 end if;
                              end if;
                           end;
                        end if;
                     end;
                  end if;
               end;
            end loop;
            Unreachable_Node := First_Node (Required_Mask and not Best_Covered);
            if Unreachable_Node = 0 then
               Unreachable_Node := A.Spawn;
            end if;
         end;
      end;
   end Check_Reachable;

   procedure Verify_Reachable
     (Reachable : out Boolean; Visited_Count : out Natural; Unreachable_Node : out Node_Id)
   is
      Visited : Node_Flags;
   begin
      Check_Reachable (State, Reachable, Visited_Count, Unreachable_Node, Visited);
   end Verify_Reachable;

   function Next_Random (Cursor : in out U64) return U64 is
      Value : U64;
   begin
      Cursor := Cursor + 16#9E3779B97F4A7C15#;
      Value := Cursor;
      Value := (Value xor Shift_Right (Value, 30)) * 16#BF58476D1CE4E5B9#;
      Value := (Value xor Shift_Right (Value, 27)) * 16#94D049BB133111EB#;
      return Value xor Shift_Right (Value, 31);
   end Next_Random;

   procedure Commit_Seed (Seed : U64; Reachable : out Boolean; Status : out I32) is
      Cursor : U64 := Seed xor Shift_Left (U64 (Algo_Revision), 32);
      Nodes : Node_List;
      Count, Remaining : Node_Id := 0;
      Visited_Count : Natural;
      Unreachable : Node_Id;
      Visited : Node_Flags;
      Probe_Ok : Boolean;
      Probe_Visited_Count : Natural;
      Probe_Unreachable : Node_Id;
      Probe_Visited : Node_Flags;
   begin
      Scratch := State;
      Check_Reachable (Scratch, Reachable, Visited_Count, Unreachable, Visited);
      if not Reachable then
         Status := Div_Err_Invalid;
         return;
      end if;
      for Id in Valid_Node_Id loop
         if Scratch.Nodes (Id).Active
           and then Visited (Id)
           and then Id /= Scratch.Spawn
           and then Scratch.Nodes (Id).Kind not in Node_Spawn | Node_Exit
         then
            Probe := Scratch;
            Probe.Nodes (Id).Required_For_Progression := True;
            Check_Reachable
              (Probe, Probe_Ok, Probe_Visited_Count, Probe_Unreachable,
               Probe_Visited);
            if Probe_Ok then
               Count := Count + 1;
               Nodes (Count) := Id;
            end if;
         end if;
      end loop;

      if Count = 0 then
         for Item of Scratch.Placements loop
            if Item.Active and then not Is_Fixed (Item) then
               if not Visited (Item.Original_Node) then
                  Reachable := False;
                  Status := Div_Err_Invalid;
                  return;
               end if;
               Probe := Scratch;
               Probe.Nodes (Item.Original_Node).Required_For_Progression := True;
               Check_Reachable
                 (Probe, Probe_Ok, Probe_Visited_Count, Probe_Unreachable,
                  Probe_Visited);
               if not Probe_Ok then
                  Reachable := False;
                  Status := Div_Err_Invalid;
                  return;
               end if;
            end if;
         end loop;
      end if;

      --  Draw without replacement, starting another shuffle when exhausted.
      for Item of Scratch.Placements loop
         if Item.Active then
            if Is_Fixed (Item) or else Count = 0 then
               Item.Node_Ref := Item.Original_Node;
            else
               if Remaining = 0 then
                  Remaining := Count;
               end if;
               declare
                  Pick : constant Valid_Node_Id :=
                    1 + Natural (Next_Random (Cursor) mod U64 (Remaining));
               begin
                  Item.Node_Ref := Nodes (Pick);
                  Nodes (Pick) := Nodes (Remaining);
                  Nodes (Remaining) := Item.Node_Ref;
                  Remaining := Remaining - 1;
               end;
            end if;
         end if;
      end loop;
      Scratch.Seed := Seed;
      Scratch.Committed := True;
      Check_Reachable (Scratch, Reachable, Visited_Count, Unreachable, Visited);
      if Reachable then
         State := Scratch;
         Status := Div_Ok;
      else
         Status := Div_Err_Invalid;
      end if;
   end Commit_Seed;

   function Get_Seed return U64 is (State.Seed);
   function Get_Algo_Revision return U32 is (Algo_Revision);
   function Is_Committed return Boolean is (State.Committed);
   function Get_Spawn_Node return Node_Id is (State.Spawn);

   function Get_Node_Count return Natural is
      Count : Natural := 0;
   begin
      for Element of State.Nodes loop
         if Element.Active then
            Count := Count + 1;
         end if;
      end loop;
      return Count;
   end Get_Node_Count;

   procedure Get_Node (Id : Valid_Node_Id; Node : out Graph_Node; Status : out I32) is
   begin
      Node := State.Nodes (Id);
      Status := (if Node.Active then Div_Ok else Div_Err_Bounds);
   end Get_Node;

   function Get_Edge_Count return Natural is
      Count : Natural := 0;
   begin
      for Element of State.Edges loop
         if Element.Active then
            Count := Count + 1;
         end if;
      end loop;
      return Count;
   end Get_Edge_Count;

   procedure Get_Edge (Id : Valid_Edge_Id; Edge : out Graph_Edge; Status : out I32) is
   begin
      Edge := State.Edges (Id);
      Status := (if Edge.Active then Div_Ok else Div_Err_Bounds);
   end Get_Edge;

   function Get_Placement_Count return Natural is
      Count : Natural := 0;
   begin
      for Element of State.Placements loop
         if Element.Active then
            Count := Count + 1;
         end if;
      end loop;
      return Count;
   end Get_Placement_Count;

   procedure Get_Placement (Id : Valid_Placement_Id; Item : out Placement; Status : out I32) is
   begin
      Item := State.Placements (Id);
      Status := (if Item.Active then Div_Ok else Div_Err_Bounds);
   end Get_Placement;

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
      Put (16#52414E44#);  --  RAND
      Put (Algo_Revision);
      Put_64 (State.Seed);
      Put (Boolean'Pos (State.Committed));
      Put (U32 (State.Spawn));
      for N of State.Nodes loop
         Put (Node_Kind'Pos (N.Kind));
         Put (Boolean'Pos (N.Required_For_Progression));
         Put (Boolean'Pos (N.Active));
      end loop;
      for E of State.Edges loop
         Put (U32 (E.From_Node));
         Put (U32 (E.To_Node));
         Put (U32 (E.Required_Key));
         Put (Boolean'Pos (E.Bidirectional));
         Put (Boolean'Pos (E.Active));
      end loop;
      for Item of State.Placements loop
         Put (Placement_Kind'Pos (Item.Kind));
         Put (U32 (Item.Node_Ref));
         Put (U32 (Item.Original_Node));
         Put (Item.Item_Id);
         Put (U32 (Item.Key_Ref));
         Put (Boolean'Pos (Item.Progression_Critical));
         Put (Boolean'Pos (Item.Active));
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
end Divinity.Randomizer;
