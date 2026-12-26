package Divinity.Rules with Preelaborate is
   use type I32, I64, U16, U32, U64;

   Max_Entities        : constant := 64;
   Max_Objects         : constant := 64;
   Max_Queue_Per_Actor : constant := 5;
   Max_Contain_Depth   : constant := 4;
   Map_Width           : constant := 32;
   Map_Height          : constant := 32;

   Q16_One       : constant Q16_16 := 65536;
   Max_Coord_Q16 : constant Q16_16 := (Map_Width + 1) * 65536;

   subtype World_Q16 is Q16_16 range -Max_Coord_Q16 .. Max_Coord_Q16;
   subtype Non_Neg_Q16 is Q16_16 range 0 .. Max_Coord_Q16;
   subtype Tile_X is Natural range 0 .. Map_Width - 1;
   subtype Tile_Y is Natural range 0 .. Map_Height - 1;

   --  Modern balance applies full duration on the first application and
   --  halves the second (minimum one tick). The third ends the effect and
   --  starts the immunity window.
   CC_Immunity_Ticks_Default : constant Natural := 30;
   CC_DR_Refresh_Limit       : constant Natural := 2;

   type Rules_Mode_Kind is (Mode_Vanilla, Mode_Modern_Balance);
   type Tile_Kind is
     (Tile_Floor, Tile_Gap, Tile_Wall, Tile_Low_Wall, Tile_Closed_Door,
      Tile_Open_Door);
   type Archetype_Kind is (Archetype_Warrior, Archetype_Survivor, Archetype_Mage);
   type Element_Kind is
     (Elem_Physical, Elem_Fire, Elem_Water, Elem_Air, Elem_Earth, Elem_Poison);
   subtype Resist_Percent is I32 range -100 .. 100;
   type Resist_Array is array (Element_Kind) of Resist_Percent;
   type Status_Kind is
     (Status_None, Status_Frozen, Status_Stunned, Status_Poisoned, Status_Burning,
      Status_Slowed);
   type Skill_Kind is
     (Skill_Melee_Strike, Skill_Power_Slash, Skill_Backstab, Skill_Freeze_Ray,
      Skill_Lightning_Stun, Skill_Fireball, Skill_Poison_Dart, Skill_Heal_Touch);

   type Entity_Id is range 0 .. Max_Entities;
   subtype Valid_Entity_Id is Entity_Id range 1 .. Max_Entities;
   type Object_Id is range 0 .. Max_Objects;
   subtype Valid_Object_Id is Object_Id range 1 .. Max_Objects;

   type Object_Kind is
     (Obj_None, Obj_Barrel, Obj_Crate, Obj_Haystack, Obj_Portable_Bed,
      Obj_Teleporter_Pyramid, Obj_Loot);
   type Container_Location_Kind is (Loc_World, Loc_Container, Loc_Inventory);
   type Queued_Action_Kind is
     (Act_None, Act_Move, Act_Attack, Act_Cast_Skill, Act_Use_Potion,
      Act_Throw_Object);
   type Action_Exec_Result is
     (Exec_None, Exec_Ok, Exec_Rejected_Range, Exec_Rejected_Resource,
      Exec_Rejected_Target, Exec_Rejected_Blocked, Exec_Rejected_Caster_CC,
      Exec_Rejected_Empty, Exec_Rejected_Not_Carried);
   type AI_Decision_Kind is
     (AI_Idle, AI_Move_Toward, AI_Attack, AI_Skip_CC, AI_Skip_Dead);

   type Character_Stats is record
      Str             : Natural range 0 .. 1000 := 0;
      Dex             : Natural range 0 .. 1000 := 0;
      Int             : Natural range 0 .. 1000 := 0;
      Con             : Natural range 0 .. 1000 := 0;
      Max_HP          : Natural range 0 .. 100_000 := 0;
      HP              : Natural range 0 .. 100_000 := 0;
      Max_Mana        : Natural range 0 .. 100_000 := 0;
      Mana            : Natural range 0 .. 100_000 := 0;
      Max_Stamina     : Natural range 0 .. 100_000 := 0;
      Stamina         : Natural range 0 .. 100_000 := 0;
      Armor           : Natural range 0 .. 100_000 := 0;
      Crit_Chance     : Natural range 0 .. 100 := 0;
      Level           : Positive range 1 .. 99 := 1;
      XP              : Natural := 0;
      Encumbrance     : Natural range 0 .. 100_000 := 0;
      Max_Encumbrance : Natural range 0 .. 100_000 := 0;
      Resists         : Resist_Array := [others => 0];
   end record;

   type Skill_Def is record
      Kind              : Skill_Kind := Skill_Melee_Strike;
      Element           : Element_Kind := Elem_Physical;
      Mana_Cost         : Natural := 0;
      Stamina_Cost      : Natural := 0;
      Base_Power        : Natural := 0;
      CC_Duration       : Natural := 0;
      Cooldown_Ticks    : Natural := 0;
      Range_Q16         : Non_Neg_Q16 := 0;
      AoE_Radius_Q16    : Non_Neg_Q16 := 0;
      Inflicts_CC       : Status_Kind := Status_None;
      Is_Offensive      : Boolean := False;
      Scaling_Coeff_Pct : Natural range 0 .. 300 := 0;
   end record;

   type Combat_Outcome is record
      Hit                : Boolean := False;
      Crit               : Boolean := False;
      Target_Died        : Boolean := False;
      CC_Rejected_Immune : Boolean := False;
      Raw_Damage         : Natural := 0;
      Final_Damage       : Natural := 0;
      Threat_Added       : Natural := 0;
      CC_Ticks_Now       : Natural := 0;
      Applied_CC         : Status_Kind := Status_None;
   end record;

   type Queued_Action is record
      Kind           : Queued_Action_Kind := Act_None;
      Target_Id      : Entity_Id := 0;
      Object_Id_Ref  : Object_Id := 0;
      Skill          : Skill_Kind := Skill_Melee_Strike;
      Center_X       : World_Q16 := 0;
      Center_Y       : World_Q16 := 0;
      AoE_Radius_Q16 : Non_Neg_Q16 := 0;
      Potion_Heal    : Natural range 0 .. 100_000 := 0;
      High_Arc       : Boolean := False;
   end record;

   type Object_Info is record
      Kind       : Object_Kind := Obj_None;
      Loc        : Container_Location_Kind := Loc_World;
      Parent_Obj : Object_Id := 0;
      Owner_Ent  : Entity_Id := 0;
      Pos_X      : World_Q16 := 0;
      Pos_Y      : World_Q16 := 0;
      HP         : Natural := 0;
      Max_HP     : Natural := 0;
      Weight     : Natural := 0;
      Alive      : Boolean := False;
   end record;

   function Current_Mode return Rules_Mode_Kind;
   function Is_Nightmare_Mode return Boolean;
   procedure Set_Nightmare_Mode (Enabled : Boolean)
     with Post => Is_Nightmare_Mode = Enabled;
   procedure Get_Nightmare_Scaling (Enemy_Mult, HP_Pct, Dmg_Pct : out Positive);
   procedure Get_Modern_Tuning
     (Divine_Unlocked : out Boolean; Summon_Pct, Shield_Pct : out Positive);
   function Modern_Scaling_Enabled return Boolean
     with Post => (if Modern_Scaling_Enabled'Result
                   then Current_Mode = Mode_Modern_Balance);
   function Current_Tick return U64;

   procedure Reset (Seed : U64 := 1; Mode : Rules_Mode_Kind := Mode_Vanilla)
     with Post => Current_Mode = Mode and Current_Tick = 0
       and not Is_Nightmare_Mode;

   procedure Set_Rules_Mode
     (Mode : Rules_Mode_Kind; Modern_Skill_Scaling : Boolean := False)
     with Post => Current_Mode = Mode
       and Modern_Scaling_Enabled = (Mode = Mode_Modern_Balance
                                     and Modern_Skill_Scaling);

   procedure Configure_From_Flags (Rules_Flags : U32)
     with Post => ((Current_Mode = Mode_Modern_Balance) =
       ((Rules_Flags and Rule_Modern_Balance) /= 0))
       and Is_Nightmare_Mode = ((Rules_Flags and Rule_Nightmare) /= 0);

   procedure Advance_Tick
     with Post => Current_Tick = Current_Tick'Old + 1;

   function Get_Tile (X : Tile_X; Y : Tile_Y) return Tile_Kind;
   function Is_Walkable_Tile (Kind : Tile_Kind) return Boolean
     with Global => null;
   function Is_Throw_Passable (Kind : Tile_Kind; High_Arc : Boolean)
     return Boolean with Global => null;
   function Is_Tile_Blocked (X : Tile_X; Y : Tile_Y) return Boolean
     with Post => (if not Is_Walkable_Tile (Get_Tile (X, Y)) then Is_Tile_Blocked'Result);

   procedure Set_Tile (X : Tile_X; Y : Tile_Y; Kind : Tile_Kind)
     with Post => Get_Tile (X, Y) = Kind;

   procedure Set_Tile_Blocked (X : Tile_X; Y : Tile_Y; Blocked : Boolean)
     with Post => (if Blocked then Is_Tile_Blocked (X, Y));

   function Tile_Center_Q16 (Tile : Natural) return World_Q16
     with Global => null,
       Pre => Tile < Natural'Max (Map_Width, Map_Height),
       Post => Tile_Center_Q16'Result = Q16_16 (Tile) * Q16_One + Q16_One / 2;

   --  Coordinate conversion clamps to the map bounds.
   function Q16_To_Tile_X (Pos_X : World_Q16) return Tile_X
     with Global => null,
       Post => Q16_To_Tile_X'Result =
         Tile_X (Q16_16'Min (Q16_16 (Tile_X'Last), Q16_16'Max (0, Pos_X / Q16_One)));

   function Q16_To_Tile_Y (Pos_Y : World_Q16) return Tile_Y
     with Global => null,
       Post => Q16_To_Tile_Y'Result =
         Tile_Y (Q16_16'Min (Q16_16 (Tile_Y'Last), Q16_16'Max (0, Pos_Y / Q16_One)));

   --  The squared distance retains all 32 fractional bits.
   function Distance_Squared_Q16 (X1, Y1, X2, Y2 : World_Q16) return I64
     with Global => null,
       Post => Distance_Squared_Q16'Result =
         (I64 (X1) - I64 (X2)) ** 2 + (I64 (Y1) - I64 (Y2)) ** 2;

   function Within_Range_Q16
     (X1, Y1, X2, Y2 : World_Q16; Range_Q16 : Non_Neg_Q16) return Boolean
     with Global => null,
       Post => Within_Range_Q16'Result =
         (Distance_Squared_Q16 (X1, Y1, X2, Y2) <= I64 (Range_Q16) ** 2);

   function Get_Skill_Def (Skill : Skill_Kind) return Skill_Def
     with Post => Get_Skill_Def'Result.Kind = Skill;

   function Is_Entity_Active (Id : Valid_Entity_Id) return Boolean;
   function Is_Entity_Alive (Id : Valid_Entity_Id) return Boolean
     with Post => (if Is_Entity_Alive'Result then Is_Entity_Active (Id));

   function Get_Entity_Stats (Id : Valid_Entity_Id) return Character_Stats
     with Post => Get_Entity_Stats'Result.HP <= Get_Entity_Stats'Result.Max_HP
       and Get_Entity_Stats'Result.Mana <= Get_Entity_Stats'Result.Max_Mana
       and Get_Entity_Stats'Result.Stamina <= Get_Entity_Stats'Result.Max_Stamina;

   procedure Get_Entity_Pos
     (Id : Valid_Entity_Id; Pos_X, Pos_Y : out World_Q16; Status : out I32)
     with Post => (if Status = Div_Ok then Is_Entity_Active (Id));

   function Get_Entity_CC (Id : Valid_Entity_Id) return Status_Kind;
   function Get_Entity_CC_Ticks (Id : Valid_Entity_Id) return Natural;
   function Get_Entity_CC_Immunity_Ticks (Id : Valid_Entity_Id) return Natural;
   function Get_Entity_CC_Refresh_Count (Id : Valid_Entity_Id) return Natural;
   function Get_Entity_Cooldown
     (Id : Valid_Entity_Id; Skill : Skill_Kind) return Natural;

   function Get_Threat (Observer, Target : Valid_Entity_Id) return Natural;
   function Get_Highest_Threat_Target (Actor : Valid_Entity_Id) return Entity_Id
     with Post => (if Get_Highest_Threat_Target'Result /= 0
                   then Is_Entity_Alive (Get_Highest_Threat_Target'Result));

   procedure Spawn_Entity
     (Id : Valid_Entity_Id; Archetype : Archetype_Kind; Is_Player : Boolean;
      Team : U8; Pos_X, Pos_Y : World_Q16; Level : Positive; Status : out I32)
     with Post => (if Status = Div_Ok then Is_Entity_Alive (Id));

   procedure Set_Entity_Resources
     (Id : Valid_Entity_Id; Mana, Stamina : Natural; Status : out I32)
     with Post => (if Status = Div_Ok then Is_Entity_Active (Id));

   procedure Set_Entity_Resist
     (Id : Valid_Entity_Id; Elem : Element_Kind; Value : Resist_Percent;
      Status : out I32)
     with Post => (if Status = Div_Ok then
                     Is_Entity_Active (Id) and then
                     Get_Entity_Stats (Id).Resists (Elem) = Value);

   procedure Apply_CC
     (Target : Valid_Entity_Id; Kind : Status_Kind; Duration_Ticks : Positive;
      Applied : out Boolean; Rejected_Immune : out Boolean; Status : out I32)
     with Post => (if Applied then
                     Status = Div_Ok and then not Rejected_Immune
                     and then Get_Entity_CC (Target) = Kind
                     and then Get_Entity_CC_Ticks (Target) in 1 .. Duration_Ticks);

   procedure Resolve_Attack
     (Attacker, Target : Valid_Entity_Id; Skill : Skill_Kind;
      Outcome : out Combat_Outcome; Status : out I32)
     with Post => (if Outcome.Target_Died then not Is_Entity_Alive (Target));

   procedure Give_XP
     (Entity : Valid_Entity_Id; Amount : Natural; Leveled_Up : out Boolean;
      Status : out I32)
     with Post => (if Leveled_Up then Status = Div_Ok);

   procedure Step_AI
     (Actor : Valid_Entity_Id; Decision : out AI_Decision_Kind;
      Chosen_Target : out Entity_Id; Outcome : out Combat_Outcome; Status : out I32)
     with Post => (if Decision in AI_Move_Toward | AI_Attack then Chosen_Target /= 0);

   --  Tactical pause queue. Slots are numbered from one.
   function Queue_Length (Actor : Valid_Entity_Id) return Natural
     with Post => Queue_Length'Result <= Max_Queue_Per_Actor;

   procedure Enqueue_Action
     (Actor : Valid_Entity_Id; Act : Queued_Action; Status : out I32)
     with Post => Queue_Length (Actor) = Queue_Length (Actor)'Old
       + (if Status = Div_Ok then 1 else 0);

   procedure Clear_Queue (Actor : Valid_Entity_Id)
     with Post => Queue_Length (Actor) = 0;

   procedure Get_Queued_Action
     (Actor : Valid_Entity_Id; Slot : Positive; Act : out Queued_Action;
      Status : out I32)
     with Post => (if Status = Div_Ok then Slot <= Queue_Length (Actor));

   procedure Execute_Next_Queued
     (Actor : Valid_Entity_Id; Result : out Action_Exec_Result;
      Outcome : out Combat_Outcome; Status : out I32)
     with Post => (if Result = Exec_Rejected_Empty then Queue_Length (Actor) = 0);

   function Is_Movable_Object (Kind : Object_Kind) return Boolean
     with Global => null;
   function Is_Container_Object (Kind : Object_Kind) return Boolean
     with Global => null;
   function Is_Pyramid (Kind : Object_Kind) return Boolean
     with Global => null, Post => Is_Pyramid'Result = (Kind = Obj_Teleporter_Pyramid);

   procedure Spawn_Object
     (Id : Valid_Object_Id; Kind : Object_Kind; Weight : Natural;
      Pos_X, Pos_Y : World_Q16; Max_HP : Positive; Status : out I32)
     with Post => (if Status = Div_Ok then Kind /= Obj_None);

   procedure Get_Object_Info
     (Id : Valid_Object_Id; Info : out Object_Info; Status : out I32)
     with Post => (if Status = Div_Ok then Info.HP <= Info.Max_HP);

   procedure Get_Effective_World_Pos
     (Id : Valid_Object_Id; Pos_X, Pos_Y : out World_Q16; Status : out I32);

   procedure Get_Containment_Depth
     (Id : Valid_Object_Id; Depth : out Natural; Status : out I32)
     with Post => (if Status = Div_Ok then Depth <= Max_Contain_Depth);

   procedure Pickup_Object
     (Actor : Valid_Entity_Id; Obj : Valid_Object_Id; Status : out I32);

   procedure Put_In_Container
     (Actor : Valid_Entity_Id; Item, Container : Valid_Object_Id; Status : out I32)
     with Post => (if Status = Div_Ok then Item /= Container);

   procedure Remove_From_Container
     (Actor : Valid_Entity_Id; Item : Valid_Object_Id; To_Inventory : Boolean;
      Drop_X, Drop_Y : World_Q16; Status : out I32);

   procedure Resolve_Contention_Put
     (Actor_A, Actor_B : Valid_Entity_Id; Item, Container_A, Container_B : Valid_Object_Id;
      Winner : out Entity_Id; Status_A, Status_B : out I32)
     with Post =>
       (if Status_A = Div_Ok then Winner = Actor_A and Status_B /= Div_Ok
        elsif Status_B = Div_Ok then Winner = Actor_B
        else Winner = 0);

   procedure Throw_Object
     (Actor : Valid_Entity_Id; Obj : Valid_Object_Id; Dest_X, Dest_Y : World_Q16;
      High_Arc : Boolean; Status : out I32);

   procedure Warp_To_Pyramid
     (Actor : Valid_Entity_Id; Pyramid_Obj : Valid_Object_Id; Status : out I32);

   procedure Destroy_Container
     (Container : Valid_Object_Id; Spilled_Count : out Natural; Status : out I32)
     with Post => Spilled_Count < Max_Objects;

   procedure Save_Checkpoint;
   procedure Load_Checkpoint (Status : out I32);

   --  Hash the canonical rules state with SHA-256.
   procedure Compute_Digest (Digest : out SHA256_Digest);
end Divinity.Rules;
