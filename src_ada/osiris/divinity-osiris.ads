package Divinity.Osiris with Preelaborate is
   use type I32;
   use type U64;

   Max_Facts           : constant := 512;
   Max_Rules           : constant := 256;
   Max_Goals           : constant := 128;
   Max_Events          : constant := 128;
   Default_Work_Budget : constant Positive := 64;

   subtype Fact_Count_Range is Natural range 0 .. Max_Facts;
   subtype Rule_Count_Range is Natural range 0 .. Max_Rules;
   subtype Goal_Count_Range is Natural range 0 .. Max_Goals;
   subtype Event_Count_Range is Natural range 0 .. Max_Events;

   type Goal_State_Kind is (Inactive, Active, Completed);
   type Action_Kind is
     (Action_None, Action_Assert_Fact, Action_Retract_Fact,
      Action_Complete_Goal, Action_Emit_Event);

   type Event_Record is record
      Id, Arg0, Arg1, Tick : U32;
   end record;

   --  Fact_Count includes inactive slots so reassertion preserves record order.
   function Fact_Count return Natural with Post => Fact_Count'Result <= Max_Facts;
   function Rule_Count return Natural with Post => Rule_Count'Result <= Max_Rules;
   function Goal_Count return Natural with Post => Goal_Count'Result <= Max_Goals;
   function Event_Count return Natural with Post => Event_Count'Result <= Max_Events;
   function Dropped_Events return U64;
   function Tick_Count return U64;
   function Has_Fact (Fact_Id : U32) return Boolean;
   function Goal_State (Goal_Id : U32) return Goal_State_Kind;

   procedure Reset with
     Post => Fact_Count = 0 and Rule_Count = 0
       and Goal_Count = 0 and Event_Count = 0 and Dropped_Events = 0;

   procedure Load_Fact
     (Fact_Id, Arg0, Arg1 : U32; Active : Boolean; Status : out I32)
     with Post => (if Status = Div_Ok then Has_Fact (Fact_Id) = Active
                   else Status = Div_Err_Bounds);

   procedure Assert_Fact (Fact_Id, Arg0, Arg1 : U32; Status : out I32)
     with Post => (if Status = Div_Ok then Has_Fact (Fact_Id)
                   else Status = Div_Err_Bounds);

   procedure Retract_Fact (Fact_Id : U32; Status : out I32)
     with Post => Status = Div_Ok and not Has_Fact (Fact_Id);

   procedure Register_Goal
     (Goal_Id, Parent_Id : U32; Initial_State : Goal_State_Kind; Status : out I32)
     with Post => (if Status = Div_Ok then Goal_State (Goal_Id) = Initial_State
                   else Status in Div_Err_Duplicate | Div_Err_Bounds);

   procedure Complete_Goal (Goal_Id : U32; Status : out I32)
     with Post => (if Status = Div_Ok then Goal_State (Goal_Id) = Completed
                   else Status = Div_Err_Invalid);

   procedure Register_Rule
     (Rule_Id, Cond_Fact_Id : U32; Action : Action_Kind;
      Target_Id, Arg0, Arg1 : U32; Status : out I32)
     with Post => (if Action = Action_None then Status = Div_Err_Invalid
                   else Status in Div_Ok | Div_Err_Duplicate | Div_Err_Bounds);

   procedure Queue_Event (Event_Id, Arg0, Arg1 : U32; Status : out I32)
     with Post => Status in Div_Ok | Div_Err_Bounds
       and (if Status = Div_Ok then Event_Count > 0
            else Event_Count = Max_Events);

   procedure Pop_Event (Found : out Boolean; Ev : out Event_Record);

   --  Each rule inspected costs one unit, including a failed condition.
   procedure Step_Rules
     (Work_Budget : Positive; Executed : out Natural; Budget_Hit : out Boolean)
     with Post => Executed <= Work_Budget
       and (if Budget_Hit then Executed = Work_Budget);

   procedure Compute_Digest (Digest : out SHA256_Digest);
end Divinity.Osiris;
