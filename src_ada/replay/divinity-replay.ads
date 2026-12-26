package Divinity.Replay with Preelaborate is
   Autosave_Slot_Count : constant := 5;
   subtype Autosave_Slot_Index is Natural range 0 .. Autosave_Slot_Count - 1;
   type Autosave_State_Kind is (Slot_Empty, Slot_Pending, Slot_Committed);
   type Autosave_Meta is record
      Valid : Boolean;
      State : Autosave_State_Kind;
      Sequence, Tick : U64;
      Zone_Id : U32;
      Digest : SHA256_Digest;
   end record;

   function Next_Autosave_Slot return Autosave_Slot_Index;
   procedure Begin_Autosave
     (Slot : Autosave_Slot_Index; Tick : U64; Zone_Id : U32; Status : out I32);
   procedure Commit_Autosave
     (Slot : Autosave_Slot_Index; Tick : U64; Zone_Id : U32;
      Digest : SHA256_Digest; Status : out I32);
   procedure Abort_Autosave (Slot : Autosave_Slot_Index);
   function Has_Committed_Autosave return Boolean;
   function Latest_Autosave_Slot return Autosave_Slot_Index;
   procedure Get_Autosave_Meta
     (Slot : Autosave_Slot_Index; Meta : out Autosave_Meta);

   Max_Script_Events : constant := 256;
   type Script_Event is record
      Tick : U64;
      Player_Idx : Player_Index;
      Action_Kind, Active : U8;
      Move_X, Move_Y : I16;
      Buttons : U32;
      Target_X, Target_Y : I32;
      Target_Id : U32;
   end record;

   procedure Push_Script_Event (Evt : Script_Event; Status : out I32);
   function Script_Event_Count return Natural;
   procedure Reset_Replay_Cursor;
   procedure Peek_Next_Replay_Event (Found : out Boolean; Evt : out Script_Event);
   procedure Pop_Replay_Event_For_Tick
     (Tick : U64; Found : out Boolean; Evt : out Script_Event);
   function Replay_Cursor_Position return Natural;

   Max_Checkpoints : constant := 128;
   type Checkpoint_Record is record
      Valid : Boolean;
      Tick : U64;
      Local_Digest : SHA256_Digest;
      Peer_Checked, Matched : Boolean;
   end record;

   type Divergence_State is record
      Diverged, Simulation_Paused : Boolean;
      First_Divergent_Tick : U64;
      Local_Digest, Peer_Digest : SHA256_Digest;
   end record;

   procedure Set_Checkpoint_Interval (Interval_Ticks : U64; Status : out I32);
   function Checkpoint_Interval return U64;
   function Should_Checkpoint (Tick : U64) return Boolean;
   procedure Record_Checkpoint
     (Tick : U64; Local_Digest : SHA256_Digest; Status : out I32);
   procedure Compare_Peer_Hash
     (Tick : U64; Peer_Digest : SHA256_Digest; Matched : out Boolean;
      Status : out I32);
   function Get_Divergence return Divergence_State;
   function Is_Simulation_Paused return Boolean;
   procedure Clear_Divergence_After_Resync (Resync_Tick : U64);

   procedure Reset;
   procedure Compute_Digest (Digest : out SHA256_Digest);
end Divinity.Replay;
