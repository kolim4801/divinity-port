package Divinity.Coop with Preelaborate is
   type Player_Id is (P1, P2);

   P2_Archetype_Bound_Apprentice : constant U32 := 16#4150_5052#;
   Max_Hotbar_Slots : constant := 12;
   Max_Bag_Slots : constant := 48;
   subtype Hotbar_Index is Natural range 0 .. Max_Hotbar_Slots - 1;
   subtype Bag_Index is Natural range 0 .. Max_Bag_Slots - 1;

   type Item_Slot is record
      Item_Id : U32;
      Quantity : U16;
      Flags : U16;
   end record;

   procedure Reset (Campaign_Id : U32 := Campaign_DD1);
   procedure Drop_In_P2
     (Spawn_X_Q16, Spawn_Y_Q16 : Q16_16; Zone_Id : U32; Status : out I32);
   procedure Drop_Out_P2 (Status : out I32);
   function P2_Connected return Boolean;
   function P2_Archetype return U32;
   function P2_Reconnect_Count return U32;

   procedure Set_P2_Hotbar_Slot (Slot : Hotbar_Index; Value : U32);
   function Get_P2_Hotbar_Slot (Slot : Hotbar_Index) return U32;
   procedure Set_P2_Bag_Slot (Slot : Bag_Index; Item : Item_Slot);
   function Get_P2_Bag_Slot (Slot : Bag_Index) return Item_Slot;

   procedure Set_Player_Position
     (Who : Player_Id; Zone_Id : U32; X_Q16, Y_Q16 : Q16_16);
   procedure Get_Player_Position
     (Who : Player_Id; Zone_Id : out U32; X_Q16, Y_Q16 : out Q16_16);

   type Camera_Mode_Kind is (Camera_Shared, Camera_Split_Dynamic);
   Default_Zoom_Q16 : constant := 65_536;
   Min_Zoom_Q16 : constant := 32_768;
   Zoom_Near_Dist_Q16 : constant := 4 * 65_536;
   Split_Enter_Dist_Q16 : constant := 16 * 65_536;
   Split_Exit_Dist_Q16 : constant := 13 * 65_536;

   type Camera_State is record
      Mode : Camera_Mode_Kind;
      Center_X_Q16, Center_Y_Q16 : Q16_16;
      Zoom_Q16 : Q16_16;
      P1_Cam_X_Q16, P1_Cam_Y_Q16 : Q16_16;
      P2_Cam_X_Q16, P2_Cam_Y_Q16 : Q16_16;
      Separation_Q16 : U64;
   end record;

   procedure Set_Split_Screen_Enabled (Enabled : Boolean);
   function Split_Screen_Enabled return Boolean;
   procedure Update_Camera (Cam : out Camera_State);

   type Pyramid_Slot is (Pyramid_Alpha, Pyramid_Beta);
   procedure Place_Pyramid
     (Slot : Pyramid_Slot; Who : Player_Id; Zone_Id : U32;
      X_Q16, Y_Q16 : Q16_16; Status : out I32);
   procedure Use_Pyramid
     (Who : Player_Id; Target_Slot : Pyramid_Slot; Status : out I32);
   procedure Get_Pyramid
     (Slot : Pyramid_Slot; Placed : out Boolean; Zone_Id : out U32;
      X_Q16, Y_Q16 : out Q16_16; Owner : out Player_Id);
   procedure Warp_P2_To_P1 (Status : out I32);

   Max_Ownership_Domains : constant := 32;
   Domain_Main_Story_Flags : constant := 0;
   Domain_Dialogue_Main : constant := 1;
   subtype Domain_Index is Natural range 0 .. Max_Ownership_Domains - 1;

   Owner_Mask_P1 : constant U32 := 1;
   Owner_Mask_P2 : constant U32 := 2;
   Owner_Mask_Both : constant U32 := 3;
   Max_Pending_Transitions : constant := 64;

   procedure Set_Main_Story_Lock (Locked : Boolean);
   function Main_Story_Locked return Boolean;
   procedure Set_Campaign_Owner_Mask
     (Domain : Domain_Index; Mask : U32; Status : out I32);
   function Get_Domain_Owner_Mask (Domain : Domain_Index) return U32;
   function Can_Player_Act_On_Domain
     (Who : Player_Id; Domain : Domain_Index; Is_Main_Story : Boolean)
      return Boolean;

   procedure Request_Ownership_Transition
     (Domain : Domain_Index; New_Mask : U32; Effective_Tick : U64;
      Status : out I32);
   procedure Advance_Tick_Boundary (Tick : U64; Applied_Count : out Natural);
   function Current_Tick return U64;

   procedure Compute_Digest (Digest : out SHA256_Digest);
end Divinity.Coop;
