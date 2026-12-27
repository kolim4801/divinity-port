--  Single-threaded deterministic simulation package (gnat.adc enforces
--  No_Tasking, No_Protected_Types, No_Allocators, and No_Secondary_Stack).
--  All operations must be invoked from the main simulation thread only.
package Divinity.Randomizer with Preelaborate is
   Algo_Revision : constant U32 := 1;

   Max_Nodes      : constant := 32;
   Max_Edges      : constant := 96;
   Max_Placements : constant := 32;
   Max_Keys       : constant := 8;

   subtype Key_Id is Natural range 0 .. Max_Keys;  --  0 means no key or unlocked.
   subtype Node_Id is Natural range 0 .. Max_Nodes;
   subtype Valid_Node_Id is Node_Id range 1 .. Max_Nodes;
   subtype Edge_Id is Natural range 0 .. Max_Edges;
   subtype Valid_Edge_Id is Edge_Id range 1 .. Max_Edges;
   subtype Placement_Id is Natural range 0 .. Max_Placements;
   subtype Valid_Placement_Id is Placement_Id range 1 .. Max_Placements;

   type Node_Kind is
     (Node_Spawn, Node_Room, Node_Treasure, Node_Shrine, Node_Encounter,
      Node_Boss, Node_Exit);
   type Placement_Kind is
     (Place_Loot, Place_Chest, Place_Shrine, Place_Enemy, Place_Key, Place_Gate);

   type Graph_Node is record
      Kind : Node_Kind := Node_Room;
      Required_For_Progression : Boolean := False;
      Active : Boolean := False;
   end record;

   type Graph_Edge is record
      From_Node, To_Node : Node_Id := 0;
      Required_Key : Key_Id := 0;
      Bidirectional : Boolean := True;
      Active : Boolean := False;
   end record;

   type Placement is record
      Kind : Placement_Kind := Place_Loot;
      Node_Ref, Original_Node : Node_Id := 0;
      Item_Id : U32 := 0;
      Key_Ref : Key_Id := 0;
      Progression_Critical : Boolean := False;
      Active : Boolean := False;
   end record;

   procedure Reset;
   procedure Load_Default_Campaign_Graph;
   procedure Add_Node
     (Id : Valid_Node_Id; Kind : Node_Kind; Required : Boolean; Status : out I32);
   procedure Set_Spawn_Node (Id : Valid_Node_Id; Status : out I32);
   procedure Add_Edge
     (Id : Valid_Edge_Id; From_Node, To_Node : Valid_Node_Id;
      Required_Key : Key_Id; Bidirectional : Boolean; Status : out I32);
   procedure Add_Placement
     (Id : Valid_Placement_Id; Kind : Placement_Kind; Node_Ref : Valid_Node_Id;
      Item_Id : U32; Key_Ref : Key_Id; Progression_Critical : Boolean; Status : out I32);

   procedure Verify_Reachable
     (Reachable : out Boolean; Visited_Count : out Natural; Unreachable_Node : out Node_Id);
   procedure Commit_Seed (Seed : U64; Reachable : out Boolean; Status : out I32);

   function Get_Seed return U64;
   function Get_Algo_Revision return U32;
   function Is_Committed return Boolean;
   function Get_Spawn_Node return Node_Id;
   function Get_Node_Count return Natural;
   function Get_Edge_Count return Natural;
   function Get_Placement_Count return Natural;

   procedure Get_Node (Id : Valid_Node_Id; Node : out Graph_Node; Status : out I32);
   procedure Get_Edge (Id : Valid_Edge_Id; Edge : out Graph_Edge; Status : out I32);
   procedure Get_Placement (Id : Valid_Placement_Id; Item : out Placement; Status : out I32);
   procedure Compute_Digest (Digest : out SHA256_Digest);
end Divinity.Randomizer;
