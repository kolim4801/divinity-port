package Divinity.Quest with Preelaborate is
   use type I32, U16, U32;

   Max_Flags  : constant := 256;
   Max_Quests : constant := 128;

   subtype Flag_Count_Range is Natural range 0 .. Max_Flags;
   subtype Quest_Count_Range is Natural range 0 .. Max_Quests;
   subtype Stage_Number is U16 range 0 .. 1000;

   type Quest_Status_Kind is (Quest_Unknown, Quest_Open, Quest_Completed);
   type Owner_Role_Kind is
     (Role_None, Role_Host, Role_Guest_1, Role_Guest_2, Role_Guest_3,
      Role_Party_Shared);

   function Flag_Count return Natural with Post => Flag_Count'Result <= Max_Flags;
   function Quest_Count return Natural with Post => Quest_Count'Result <= Max_Quests;
   function Get_Flag (Flag_Id : U32) return Boolean;
   function Quest_Status (Quest_Id : U32) return Quest_Status_Kind;
   function Quest_Stage (Quest_Id : U32) return Stage_Number
     with Post => (if Quest_Status (Quest_Id) = Quest_Unknown
                   then Quest_Stage'Result = 0);
   function Quest_Owner (Quest_Id : U32) return Owner_Role_Kind
     with Post => (if Quest_Status (Quest_Id) = Quest_Unknown
                   then Quest_Owner'Result = Role_None);

   procedure Reset with Post => Flag_Count = 0 and Quest_Count = 0;

   procedure Set_Flag (Flag_Id : U32; Value : Boolean; Status : out I32)
     with Post => (if Status = Div_Ok then Get_Flag (Flag_Id) = Value
                   else Status = Div_Err_Bounds and Flag_Count = Max_Flags);

   procedure Open_Quest
     (Quest_Id : U32; Initial_Stage : Stage_Number;
      Owner : Owner_Role_Kind; Status : out I32)
     with Post =>
       (if Quest_Id = 0 then Status = Div_Err_Invalid
        elsif Status = Div_Ok then
          Quest_Status (Quest_Id) = Quest_Open
          and Quest_Stage (Quest_Id) = Initial_Stage
          and Quest_Owner (Quest_Id) = Owner
        else Status in Div_Err_Duplicate | Div_Err_Bounds);

   procedure Advance_Quest_Stage
     (Quest_Id : U32; New_Stage : Stage_Number; Status : out I32)
     with Post =>
       (if Status = Div_Ok then
          Quest_Status (Quest_Id) = Quest_Open and Quest_Stage (Quest_Id) = New_Stage
        else Status = Div_Err_Invalid);

   procedure Complete_Quest (Quest_Id : U32; Status : out I32)
     with Post => (if Status = Div_Ok then Quest_Status (Quest_Id) = Quest_Completed
                   else Status = Div_Err_Invalid);

   procedure Set_Owner_Role
     (Quest_Id : U32; Owner : Owner_Role_Kind; Status : out I32)
     with Post => (if Status = Div_Ok then Quest_Owner (Quest_Id) = Owner
                   else Status = Div_Err_Invalid);

   function Evaluate_Branch
     (Quest_Id : U32; Min_Stage : Stage_Number; Flag_Id : U32;
      Expected_Flag : Boolean; Actor_Role : Owner_Role_Kind) return Boolean
     with Post => Evaluate_Branch'Result =
       (Get_Flag (Flag_Id) = Expected_Flag and then
          (Quest_Id = 0 or else
             (Quest_Status (Quest_Id) /= Quest_Unknown
              and then Quest_Stage (Quest_Id) >= Min_Stage
              and then Quest_Owner (Quest_Id) in Role_None | Role_Party_Shared | Actor_Role)));

   procedure Compute_Digest (Digest : out SHA256_Digest);
end Divinity.Quest;
