with Interfaces;

package body Divinity.Rules is
   use type U8;
   type Tile_Map is array (Tile_X, Tile_Y) of Tile_Kind;
   type Block_Map is array (Tile_X, Tile_Y) of Boolean;
   type Cooldown_Array is array (Skill_Kind) of Natural;
   type Threat_Array is array (Valid_Entity_Id) of Natural;
   type Action_Array is array (1 .. Max_Queue_Per_Actor) of Queued_Action;

   type Entity_Record is record
      Active, Is_Player : Boolean := False;
      Archetype : Archetype_Kind := Archetype_Warrior;
      Team : U8 := 0;
      X, Y : World_Q16 := 0;
      Stats : Character_Stats;
      CC : Status_Kind := Status_None;
      CC_Ticks, Immunity, Refresh_Count, DR_Window : Natural := 0;
      Cooldown : Cooldown_Array;
      Threat : Threat_Array;
      Queue : Action_Array;
      Count : Natural range 0 .. Max_Queue_Per_Actor := 0;
   end record;

   type Entity_Array is array (Valid_Entity_Id) of Entity_Record;
   type Object_Array is array (Valid_Object_Id) of Object_Info;
   type Lock_Ticks is array (Valid_Object_Id) of U64;
   type Lock_Actors is array (Valid_Object_Id) of Entity_Id;
   type Obj_Gen_Array is array (Valid_Object_Id) of U32;
   type Queued_Obj_Gen_Array is
     array (Valid_Entity_Id, 1 .. Max_Queue_Per_Actor) of U32;
   type Arena is record
      Mode : Rules_Mode_Kind;
      Scaling : Boolean;
      Nightmare : Boolean;
      Tick, RNG : U64;
      Tiles : Tile_Map;
      Dynamic_Blocked : Block_Map;
      Entities : Entity_Array;
      Objects : Object_Array;
      Obj_Lock_Tick : Lock_Ticks;
      Obj_Lock_Actor : Lock_Actors;
      Obj_Gen : Obj_Gen_Array;
      Obj_Gen_At_Enqueue : Queued_Obj_Gen_Array;
   end record;

   Empty_Arena : constant Arena :=
     (Mode => Mode_Vanilla, Scaling => False, Nightmare => False, Tick => 0, RNG => 1,
      Tiles => [others => [others => Tile_Floor]],
      Dynamic_Blocked => [others => [others => False]],
      Entities => [others =>
        (Stats => (Resists => [others => 0], others => <>),
         Cooldown => [others => 0], Threat => [others => 0], others => <>)],
      Objects => [others => (others => <>)],
      Obj_Lock_Tick => [others => 0], Obj_Lock_Actor => [others => 0],
      Obj_Gen => [others => 0], Obj_Gen_At_Enqueue => [others => [others => 0]]);
   State, Saved_State : Arena :=
     (Mode => Mode_Vanilla, Scaling => False, Nightmare => False, Tick => 0, RNG => 1,
      Tiles => [others => [others => Tile_Floor]],
      Dynamic_Blocked => [others => [others => False]],
      Entities => [others =>
        (Stats => (Resists => [others => 0], others => <>),
         Cooldown => [others => 0], Threat => [others => 0], others => <>)],
      Objects => [others => (others => <>)],
      Obj_Lock_Tick => [others => 0], Obj_Lock_Actor => [others => 0],
      Obj_Gen => [others => 0], Obj_Gen_At_Enqueue => [others => [others => 0]]);
   Has_Checkpoint : Boolean := False;
   Entities : Entity_Array renames State.Entities;
   Objects : Object_Array renames State.Objects;

   procedure Sync_Inventory (Actor : Valid_Entity_Id; X, Y : World_Q16);
   procedure Drop_Entity_Inventory (Id : Valid_Entity_Id);

   function Current_Mode return Rules_Mode_Kind is (State.Mode);
   function Is_Nightmare_Mode return Boolean is (State.Nightmare);
   function Modern_Scaling_Enabled return Boolean is (State.Scaling);
   function Current_Tick return U64 is (State.Tick);

   procedure Set_Nightmare_Mode (Enabled : Boolean) is
   begin
      State.Nightmare := Enabled;
   end Set_Nightmare_Mode;

   procedure Get_Nightmare_Scaling (Enemy_Mult, HP_Pct, Dmg_Pct : out Positive) is
   begin
      if State.Nightmare then
         Enemy_Mult := 3;
         HP_Pct := 150;
         Dmg_Pct := 135;
      else
         Enemy_Mult := 1;
         HP_Pct := 100;
         Dmg_Pct := 100;
      end if;
   end Get_Nightmare_Scaling;

   procedure Get_Modern_Tuning
     (Divine_Unlocked : out Boolean; Summon_Pct, Shield_Pct : out Positive) is
   begin
      case State.Mode is
         when Mode_Vanilla =>
            Divine_Unlocked := False;
            Summon_Pct := 100;
            Shield_Pct := 100;
         when Mode_Modern_Balance =>
            Divine_Unlocked := True;
            Summon_Pct := 145;
            Shield_Pct := 135;
      end case;
   end Get_Modern_Tuning;

   procedure Reset (Seed : U64 := 1; Mode : Rules_Mode_Kind := Mode_Vanilla) is
   begin
      State := Empty_Arena;
      Saved_State := Empty_Arena;
      Has_Checkpoint := False;
      State.RNG := Seed;
      State.Mode := Mode;
   end Reset;

   procedure Set_Rules_Mode
     (Mode : Rules_Mode_Kind; Modern_Skill_Scaling : Boolean := False) is
   begin
      if Mode /= State.Mode then
         for E of Entities loop
            E.Immunity := 0;
            E.Refresh_Count := 0;
            E.DR_Window := 0;
         end loop;
      end if;
      State.Mode := Mode;
      State.Scaling := Mode = Mode_Modern_Balance and Modern_Skill_Scaling;
   end Set_Rules_Mode;

   procedure Configure_From_Flags (Rules_Flags : U32) is
   begin
      Set_Rules_Mode (if (Rules_Flags and Rule_Modern_Balance) /= 0
                      then Mode_Modern_Balance else Mode_Vanilla);
      Set_Nightmare_Mode ((Rules_Flags and Rule_Nightmare) /= 0);
   end Configure_From_Flags;

   --  SplitMix64. A zero seed follows the same sequence rules as any other.
   function Roll return Natural is
      use Interfaces;
      Z : U64;
   begin
      State.RNG := State.RNG + 16#9E3779B97F4A7C15#;
      Z := State.RNG;
      Z := (Z xor Shift_Right (Z, 30)) * 16#BF58476D1CE4E5B9#;
      Z := (Z xor Shift_Right (Z, 27)) * 16#94D049BB133111EB#;
      return Natural ((Z xor Shift_Right (Z, 31)) mod 100);
   end Roll;

   function Hard_CC (Kind : Status_Kind) return Boolean is
     (Kind in Status_Frozen | Status_Stunned);

   procedure Advance_Tick is
      procedure Decay (Value : in out Natural) is
      begin
         if Value > 0 then
            Value := Value - 1;
         end if;
      end Decay;
   begin
      State.Tick := State.Tick + 1;
      State.Obj_Lock_Actor := [others => 0];
      State.Obj_Lock_Tick := [others => 0];
      for E of Entities loop
         if E.Active then
            if E.Immunity > 0 then
               Decay (E.Immunity);
               if E.Immunity = 0 then
                  E.Refresh_Count := 0;
               end if;
            elsif not Hard_CC (E.CC) then
               Decay (E.DR_Window);
               if E.DR_Window = 0 then
                  E.Refresh_Count := 0;
               end if;
            end if;
            Decay (E.CC_Ticks);
            if E.CC_Ticks = 0 then
               E.CC := Status_None;
            end if;
            for T of E.Cooldown loop
               Decay (T);
            end loop;
            for T of E.Threat loop
               Decay (T);
            end loop;
         end if;
      end loop;
   end Advance_Tick;

   function Get_Tile (X : Tile_X; Y : Tile_Y) return Tile_Kind is
     (State.Tiles (X, Y));

   function Is_Walkable_Tile (Kind : Tile_Kind) return Boolean is
     (Kind in Tile_Floor | Tile_Open_Door);

   function Is_Throw_Passable (Kind : Tile_Kind; High_Arc : Boolean)
     return Boolean is
     (Kind in Tile_Floor | Tile_Gap | Tile_Low_Wall | Tile_Open_Door
      or else (High_Arc and Kind = Tile_Wall));

   function Is_Tile_Blocked (X : Tile_X; Y : Tile_Y) return Boolean is
     (State.Dynamic_Blocked (X, Y) or else not Is_Walkable_Tile (Get_Tile (X, Y)));

   procedure Set_Tile (X : Tile_X; Y : Tile_Y; Kind : Tile_Kind) is
   begin
      State.Tiles (X, Y) := Kind;
   end Set_Tile;

   procedure Set_Tile_Blocked (X : Tile_X; Y : Tile_Y; Blocked : Boolean) is
   begin
      State.Dynamic_Blocked (X, Y) := Blocked;
   end Set_Tile_Blocked;

   function Tile_Center_Q16 (Tile : Natural) return World_Q16 is
     (Q16_16 (Tile) * Q16_One + Q16_One / 2);

   function Q16_To_Tile_X (Pos_X : World_Q16) return Tile_X is
     (Integer'Max (0, Integer'Min (Tile_X'Last, Integer (Pos_X / Q16_One))));

   function Q16_To_Tile_Y (Pos_Y : World_Q16) return Tile_Y is
     (Integer'Max (0, Integer'Min (Tile_Y'Last, Integer (Pos_Y / Q16_One))));

   function Distance_Squared_Q16 (X1, Y1, X2, Y2 : World_Q16) return I64 is
     (I64 (X1 - X2) ** 2 + I64 (Y1 - Y2) ** 2);

   function Within_Range_Q16
     (X1, Y1, X2, Y2 : World_Q16; Range_Q16 : Non_Neg_Q16) return Boolean is
     (Distance_Squared_Q16 (X1, Y1, X2, Y2) <= I64 (Range_Q16) ** 2);

   function Can_Land (X, Y : World_Q16) return Boolean is
     (X in 0 .. Map_Width * Q16_One - 1 and then Y in 0 .. Map_Height * Q16_One - 1
      and then not Is_Tile_Blocked (Q16_To_Tile_X (X), Q16_To_Tile_Y (Y)));

   --  Visit every tile entered by the segment, including very short corner crossings.
   function Segment_Clear
     (X0, Y0, X1, Y1 : World_Q16; Throwing, High_Arc : Boolean)
      return Boolean
   is
      DX : constant I64 := I64 (X1) - I64 (X0);
      DY : constant I64 := I64 (Y1) - I64 (Y0);
      AX : constant I64 := abs DX;
      AY : constant I64 := abs DY;
      X : Integer := Q16_To_Tile_X (X0);
      Y : Integer := Q16_To_Tile_Y (Y0);
      TX : constant Integer := Q16_To_Tile_X (X1);
      TY : constant Integer := Q16_To_Tile_Y (Y1);
      SX : constant Integer := (if DX > 0 then 1 else -1);
      SY : constant Integer := (if DY > 0 then 1 else -1);
      NX : I64 := (if DX > 0 then I64 (X + 1) * I64 (Q16_One) - I64 (X0)
                   else I64 (X0) - I64 (X) * I64 (Q16_One));
      NY : I64 := (if DY > 0 then I64 (Y + 1) * I64 (Q16_One) - I64 (Y0)
                   else I64 (Y0) - I64 (Y) * I64 (Q16_One));
      function Clear_Tile (Tile_X, Tile_Y : Integer) return Boolean is
        (if Throwing then
            Is_Throw_Passable (Get_Tile (Tile_X, Tile_Y), High_Arc)
         else Can_Land (Tile_Center_Q16 (Tile_X), Tile_Center_Q16 (Tile_Y)));
   begin
      if X0 not in 0 .. Map_Width * Q16_One - 1
        or else Y0 not in 0 .. Map_Height * Q16_One - 1
        or else X1 not in 0 .. Map_Width * Q16_One - 1
        or else Y1 not in 0 .. Map_Height * Q16_One - 1
      then
         return False;
      end if;
      if Throwing and then not Clear_Tile (X, Y) then
         return False;
      elsif X = TX and then Y = TY and then not Throwing
        and then not Can_Land (X1, Y1)
      then
         return False;
      end if;
      while X /= TX or else Y /= TY loop
         if X = TX then
            Y := Y + SY;
            NY := NY + I64 (Q16_One);
         elsif Y = TY then
            X := X + SX;
            NX := NX + I64 (Q16_One);
         elsif NX * AY < NY * AX then
            X := X + SX;
            NX := NX + I64 (Q16_One);
         elsif NX * AY > NY * AX then
            Y := Y + SY;
            NY := NY + I64 (Q16_One);
         else
            if not Clear_Tile (X + SX, Y)
              or else not Clear_Tile (X, Y + SY)
              or else not Clear_Tile (X + SX, Y + SY)
            then
               return False;
            end if;
            X := X + SX;
            Y := Y + SY;
            NX := NX + I64 (Q16_One);
            NY := NY + I64 (Q16_One);
         end if;
         if not Clear_Tile (X, Y) then
            return False;
         end if;
      end loop;
      return True;
   end Segment_Clear;

   function Throw_Path_Clear
     (X0, Y0, X1, Y1 : World_Q16; High_Arc : Boolean) return Boolean;

   function Get_Skill_Def (Skill : Skill_Kind) return Skill_Def is
      --  Costs, power, duration, cooldown, reach, radius, effect and scaling.
      function Define
        (Element : Element_Kind; Mana, Stamina, Power, Duration, Cooldown,
         Reach, Radius : Natural; Effect : Status_Kind; Scaling : Natural)
         return Skill_Def is
        ((Skill, Element, Mana, Stamina, Power, Duration, Cooldown,
          Q16_16 (Reach) * Q16_One, Q16_16 (Radius) * Q16_One,
          Effect, Skill /= Skill_Heal_Touch, Scaling));
   begin
      case Skill is
         when Skill_Melee_Strike =>
            return Define (Elem_Physical, 0, 0, 14, 0, 0, 2, 0, Status_None, 100);
         when Skill_Power_Slash =>
            return Define (Elem_Physical, 0, 12, 28, 0, 3, 2, 0, Status_None, 150);
         when Skill_Backstab =>
            return Define (Elem_Physical, 0, 8, 24, 0, 2, 2, 0, Status_None, 130);
         when Skill_Freeze_Ray =>
            return Define (Elem_Water, 8, 0, 10, 6, 2, 8, 0, Status_Frozen, 80);
         when Skill_Lightning_Stun =>
            return Define (Elem_Air, 10, 0, 16, 4, 3, 8, 0, Status_Stunned, 90);
         when Skill_Fireball =>
            return Define (Elem_Fire, 12, 0, 30, 0, 3, 9, 2, Status_None, 120);
         when Skill_Poison_Dart =>
            return Define (Elem_Poison, 5, 0, 12, 8, 2, 7, 0, Status_Poisoned, 75);
         when Skill_Heal_Touch =>
            return Define (Elem_Water, 8, 0, 24, 0, 2, 2, 0, Status_None, 100);
      end case;
   end Get_Skill_Def;

   function Is_Entity_Active (Id : Valid_Entity_Id) return Boolean is
     (Entities (Id).Active);
   function Is_Entity_Alive (Id : Valid_Entity_Id) return Boolean is
     (Entities (Id).Active and then Entities (Id).Stats.HP > 0);
   function Get_Entity_Stats (Id : Valid_Entity_Id) return Character_Stats is
     (Entities (Id).Stats);

   procedure Get_Entity_Pos
     (Id : Valid_Entity_Id; Pos_X, Pos_Y : out World_Q16; Status : out I32) is
   begin
      Pos_X := Entities (Id).X;
      Pos_Y := Entities (Id).Y;
      Status := (if Is_Entity_Active (Id) then Div_Ok else Div_Err_Invalid);
   end Get_Entity_Pos;

   function Get_Entity_CC (Id : Valid_Entity_Id) return Status_Kind is
     (Entities (Id).CC);
   function Get_Entity_CC_Ticks (Id : Valid_Entity_Id) return Natural is
     (Entities (Id).CC_Ticks);
   function Get_Entity_CC_Immunity_Ticks (Id : Valid_Entity_Id) return Natural is
     (Entities (Id).Immunity);
   function Get_Entity_CC_Refresh_Count (Id : Valid_Entity_Id) return Natural is
     (Entities (Id).Refresh_Count);
   function Get_Entity_Cooldown
     (Id : Valid_Entity_Id; Skill : Skill_Kind) return Natural is
     (Entities (Id).Cooldown (Skill));
   function Get_Threat (Observer, Target : Valid_Entity_Id) return Natural is
     (Entities (Observer).Threat (Target));

   function Get_Highest_Threat_Target (Actor : Valid_Entity_Id) return Entity_Id is
      Best : Entity_Id := 0;
   begin
      if Is_Entity_Alive (Actor) then
         for Id in Valid_Entity_Id loop
            if Is_Entity_Alive (Id) and then Entities (Id).Team /= Entities (Actor).Team
              and then (Best = 0 or else Get_Threat (Actor, Id) > Get_Threat (Actor, Best))
            then
               Best := Id;
            end if;
         end loop;
      end if;
      return Best;
   end Get_Highest_Threat_Target;

   procedure Grow (S : in out Character_Stats; Levels : Natural) is
   begin
      S.Level := S.Level + Levels;
      S.Str := S.Str + Levels;
      S.Dex := S.Dex + Levels;
      S.Int := S.Int + Levels;
      S.Con := S.Con + Levels;
      S.Max_HP := S.Max_HP + 12 * Levels;
      S.Max_Mana := S.Max_Mana + 6 * Levels;
      S.Max_Stamina := S.Max_Stamina + 5 * Levels;
      S.Max_Encumbrance := S.Str * 10;
      S.HP := S.Max_HP;
      S.Mana := S.Max_Mana;
      S.Stamina := S.Max_Stamina;
   end Grow;

   procedure Spawn_Entity
     (Id : Valid_Entity_Id; Archetype : Archetype_Kind; Is_Player : Boolean;
      Team : U8; Pos_X, Pos_Y : World_Q16; Level : Positive; Status : out I32)
   is
      E : Entity_Record renames Entities (Id);
   begin
      if E.Active then
         Status := Div_Err_Duplicate;
         return;
      elsif Level > 99 or else not Can_Land (Pos_X, Pos_Y) then
         Status := Div_Err_Bounds;
         return;
      end if;
      E.Active := True;
      E.Archetype := Archetype;
      E.Is_Player := Is_Player;
      E.Team := Team;
      E.X := Pos_X;
      E.Y := Pos_Y;
      case Archetype is
         when Archetype_Warrior =>
            E.Stats := (Str => 18, Dex => 10, Int => 6, Con => 16, Max_HP => 150,
                        Max_Mana => 30, Max_Stamina => 100, Armor => 6,
                        Crit_Chance => 8, others => <>);
         when Archetype_Survivor =>
            E.Stats := (Str => 11, Dex => 18, Int => 9, Con => 12, Max_HP => 115,
                        Max_Mana => 50, Max_Stamina => 90, Armor => 3,
                        Crit_Chance => 16, others => <>);
         when Archetype_Mage =>
            E.Stats := (Str => 6, Dex => 9, Int => 20, Con => 9, Max_HP => 90,
                        Max_Mana => 120, Max_Stamina => 60, Armor => 1,
                        Crit_Chance => 6, others => <>);
      end case;
      Grow (E.Stats, Level - 1);
      Status := Div_Ok;
   end Spawn_Entity;

   procedure Set_Entity_Resources
     (Id : Valid_Entity_Id; Mana, Stamina : Natural; Status : out I32)
   is
      S : Character_Stats renames Entities (Id).Stats;
   begin
      Status := Div_Err_Invalid;
      if Is_Entity_Active (Id) then
         S.Mana := Natural'Min (Mana, S.Max_Mana);
         S.Stamina := Natural'Min (Stamina, S.Max_Stamina);
         Status := Div_Ok;
      end if;
   end Set_Entity_Resources;

   procedure Set_Entity_Resist
     (Id : Valid_Entity_Id; Elem : Element_Kind; Value : Resist_Percent;
      Status : out I32) is
   begin
      Status := Div_Err_Invalid;
      if Is_Entity_Active (Id) then
         Entities (Id).Stats.Resists (Elem) := Value;
         Status := Div_Ok;
      end if;
   end Set_Entity_Resist;


   procedure Apply_CC
     (Target : Valid_Entity_Id; Kind : Status_Kind; Duration_Ticks : Positive;
      Applied : out Boolean; Rejected_Immune : out Boolean; Status : out I32)
   is
      E : Entity_Record renames Entities (Target);
   begin
      Applied := False;
      Rejected_Immune := False;
      Status := Div_Err_Invalid;
      if not Is_Entity_Alive (Target) or else Kind = Status_None then
         return;
      end if;
      Status := Div_Ok;
      if not Hard_CC (Kind) and then Hard_CC (E.CC) and then E.CC_Ticks > 0 then
         return;
      end if;
      if Hard_CC (Kind) and then State.Mode = Mode_Modern_Balance then
         if E.Immunity > 0 then
            Rejected_Immune := True;
            return;
         elsif E.Refresh_Count >= CC_DR_Refresh_Limit then
            if Hard_CC (E.CC) then
               E.CC := Status_None;
               E.CC_Ticks := 0;
            end if;
            E.Immunity := CC_Immunity_Ticks_Default;
            E.Refresh_Count := 0;
            E.DR_Window := 0;
            Rejected_Immune := True;
            return;
         end if;
         E.Refresh_Count := E.Refresh_Count + 1;
         E.CC_Ticks := (if E.Refresh_Count = 1 then Duration_Ticks
                        else Natural'Max (1, Duration_Ticks / 2));
         E.DR_Window := Natural'Min
           (E.CC_Ticks, Natural'Last - CC_Immunity_Ticks_Default)
           + CC_Immunity_Ticks_Default;
      else
         E.CC_Ticks := Duration_Ticks;
      end if;
      E.CC := Kind;
      Applied := True;
   end Apply_CC;

   procedure Resolve_Attack
     (Attacker, Target : Valid_Entity_Id; Skill : Skill_Kind;
      Outcome : out Combat_Outcome; Status : out I32)
   is
      A : Entity_Record renames Entities (Attacker);
      T : Entity_Record renames Entities (Target);
      Def : constant Skill_Def := Get_Skill_Def (Skill);
      Stat, Raw, Damage, Added : Natural;
      Applied, Rejected : Boolean;
      CC_Status : I32;
   begin
      Outcome := (others => <>);
      Status := Div_Err_Invalid;
      if not Is_Entity_Alive (Attacker) or else not Is_Entity_Alive (Target) then
         return;
      elsif Hard_CC (A.CC) and then A.CC_Ticks > 0 then
         return;
      elsif not Within_Range_Q16 (A.X, A.Y, T.X, T.Y, Def.Range_Q16) then
         Status := Div_Err_Bounds;
         return;
      elsif not Segment_Clear (A.X, A.Y, T.X, T.Y, True, False) then
         Status := Div_Err_Bounds;
         return;
      elsif A.Cooldown (Skill) > 0 or else A.Stats.Mana < Def.Mana_Cost
        or else A.Stats.Stamina < Def.Stamina_Cost
      then
         return;
      end if;
      A.Stats.Mana := A.Stats.Mana - Def.Mana_Cost;
      A.Stats.Stamina := A.Stats.Stamina - Def.Stamina_Cost;
      A.Cooldown (Skill) := Def.Cooldown_Ticks;
      Status := Div_Ok;
      if not Def.Is_Offensive then
         T.Stats.HP := Natural'Min
           (T.Stats.Max_HP, T.Stats.HP + Def.Base_Power
            + (if Modern_Scaling_Enabled then A.Stats.Int / 2 else 0));
         Outcome.Hit := True;
         return;
      end if;
      if not Hard_CC (T.CC) and then
        Integer (Roll) >= Integer'Min
          (95, Integer'Max (25, 75 + 2 * A.Stats.Dex - 2 * T.Stats.Dex))
      then
         return;
      end if;
      Outcome.Hit := True;
      Stat := (if Def.Element = Elem_Physical then A.Stats.Str else A.Stats.Int);
      Raw := Def.Base_Power +
        (if Modern_Scaling_Enabled then
            Stat * Def.Scaling_Coeff_Pct / 100 + A.Stats.Level * 2
         else Stat / 4);
      Outcome.Crit := Roll < A.Stats.Crit_Chance;
      if Outcome.Crit then
         Raw := Raw * 3 / 2;
      end if;
      Outcome.Raw_Damage := Raw;
      Damage := (if Def.Element = Elem_Physical then
                    (if Raw > T.Stats.Armor then Raw - T.Stats.Armor else 1)
                 else Raw);
      if T.Stats.Resists (Def.Element) = 100 then
         Damage := 0;
      else
         Damage := Natural'Max
           (1, Natural (I64 (Damage) * I64 (100 - T.Stats.Resists (Def.Element)) / 100));
      end if;
      Outcome.Final_Damage := Damage;
      T.Stats.HP := (if Damage >= T.Stats.HP then 0 else T.Stats.HP - Damage);
      Outcome.Target_Died := T.Stats.HP = 0;
      if Outcome.Target_Died then
         Drop_Entity_Inventory (Target);
      end if;
      Added := Damage + 5;
      T.Threat (Attacker) := Natural'Min (T.Threat (Attacker), Natural'Last - Added) + Added;
      Outcome.Threat_Added := Added;
      if Def.AoE_Radius_Q16 > 0 then
         for Id in Valid_Entity_Id loop
            if Id /= Target and then Is_Entity_Alive (Id)
              and then Entities (Id).Team /= A.Team
              and then Within_Range_Q16
                (T.X, T.Y, Entities (Id).X, Entities (Id).Y, Def.AoE_Radius_Q16)
              and then Segment_Clear (T.X, T.Y, Entities (Id).X, Entities (Id).Y, True, False)
            then
               declare
                  Victim : Entity_Record renames Entities (Id);
                  Splash : Natural :=
                    (if Def.Element = Elem_Physical then
                        (if Raw > Victim.Stats.Armor then Raw - Victim.Stats.Armor else 1)
                     else Raw);
               begin
                  if Victim.Stats.Resists (Def.Element) = 100 then
                     Splash := 0;
                  else
                     Splash := Natural'Max
                       (1, Natural (I64 (Splash) *
                          I64 (100 - Victim.Stats.Resists (Def.Element)) / 100));
                  end if;
                  Victim.Stats.HP :=
                    (if Splash >= Victim.Stats.HP then 0 else Victim.Stats.HP - Splash);
                  if Victim.Stats.HP = 0 then
                     Drop_Entity_Inventory (Id);
                  end if;
                  Added := Splash + 5;
                  Victim.Threat (Attacker) :=
                    Natural'Min (Victim.Threat (Attacker), Natural'Last - Added) + Added;
               end;
            end if;
         end loop;
      end if;
      if Def.Inflicts_CC /= Status_None and then T.Stats.HP > 0
        and then Def.CC_Duration > 0
      then
         Apply_CC (Target, Def.Inflicts_CC, Def.CC_Duration,
                   Applied, Rejected, CC_Status);
         if Applied then
            Outcome.Applied_CC := Def.Inflicts_CC;
         end if;
         Outcome.CC_Rejected_Immune := Rejected;
         Outcome.CC_Ticks_Now := T.CC_Ticks;
      end if;
   end Resolve_Attack;

   procedure Give_XP
     (Entity : Valid_Entity_Id; Amount : Natural; Leveled_Up : out Boolean;
      Status : out I32)
   is
      S : Character_Stats renames Entities (Entity).Stats;
   begin
      Leveled_Up := False;
      Status := Div_Err_Invalid;
      if not Is_Entity_Alive (Entity) then
         return;
      end if;
      S.XP := Natural'Min (S.XP, Natural'Last - Amount) + Amount;
      while S.Level < 99 and then S.XP >= S.Level * 100 loop
         S.XP := S.XP - S.Level * 100;
         Grow (S, 1);
         Leveled_Up := True;
      end loop;
      Status := Div_Ok;
   end Give_XP;

   procedure Step_AI
     (Actor : Valid_Entity_Id; Decision : out AI_Decision_Kind;
      Chosen_Target : out Entity_Id; Outcome : out Combat_Outcome; Status : out I32)
   is
      E : Entity_Record renames Entities (Actor);
      X, Y, DX, DY : World_Q16;
   begin
      Decision := AI_Idle;
      Chosen_Target := 0;
      Outcome := (others => <>);
      Status := Div_Ok;
      if not Is_Entity_Alive (Actor) then
         Decision := AI_Skip_Dead;
         return;
      elsif Hard_CC (E.CC) then
         Decision := AI_Skip_CC;
         return;
      end if;
      Chosen_Target := Get_Highest_Threat_Target (Actor);
      if Chosen_Target = 0 then
         return;
      end if;
      declare
         T : Entity_Record renames Entities (Chosen_Target);
      begin
         if Within_Range_Q16 (E.X, E.Y, T.X, T.Y, 2 * Q16_One)
           and then Segment_Clear (E.X, E.Y, T.X, T.Y, True, False)
         then
            Decision := AI_Attack;
            Resolve_Attack (Actor, Chosen_Target, Skill_Melee_Strike, Outcome, Status);
         else
            DX := World_Q16'Max (-Q16_One, World_Q16'Min (Q16_One, T.X - E.X));
            DY := World_Q16'Max (-Q16_One, World_Q16'Min (Q16_One, T.Y - E.Y));
            X := E.X + DX;
            Y := E.Y + DY;
            X := World_Q16'Max (0, World_Q16'Min (Map_Width * Q16_One - 1, X));
            Y := World_Q16'Max (0, World_Q16'Min (Map_Height * Q16_One - 1, Y));
            if Segment_Clear (E.X, E.Y, X, Y, False, False) then
               E.X := X;
               E.Y := Y;
               Sync_Inventory (Actor, E.X, E.Y);
               Decision := AI_Move_Toward;
            elsif DX /= 0 and then Segment_Clear (E.X, E.Y, X, E.Y, False, False) then
               E.X := X;
               Sync_Inventory (Actor, E.X, E.Y);
               Decision := AI_Move_Toward;
            elsif DY /= 0 and then Segment_Clear (E.X, E.Y, E.X, Y, False, False) then
               E.Y := Y;
               Sync_Inventory (Actor, E.X, E.Y);
               Decision := AI_Move_Toward;
            end if;
         end if;
      end;
   end Step_AI;

   function Queue_Length (Actor : Valid_Entity_Id) return Natural is
     (Entities (Actor).Count);

   procedure Enqueue_Action
     (Actor : Valid_Entity_Id; Act : Queued_Action; Status : out I32) is
      E : Entity_Record renames Entities (Actor);
   begin
      Status := Div_Err_Invalid;
      if not Is_Entity_Alive (Actor) or else Act.Kind = Act_None then
         return;
      elsif E.Count = Max_Queue_Per_Actor then
         Status := Div_Err_Bounds;
         return;
      end if;
      E.Count := E.Count + 1;
      E.Queue (E.Count) := Act;
      State.Obj_Gen_At_Enqueue (Actor, E.Count) :=
        (if Act.Kind = Act_Throw_Object and then Act.Object_Id_Ref /= 0
         then State.Obj_Gen (Act.Object_Id_Ref) else 0);
      Status := Div_Ok;
   end Enqueue_Action;

   procedure Clear_Queue (Actor : Valid_Entity_Id) is
   begin
      Entities (Actor).Count := 0;
   end Clear_Queue;

   procedure Get_Queued_Action
     (Actor : Valid_Entity_Id; Slot : Positive; Act : out Queued_Action;
      Status : out I32) is
   begin
      Act := (others => <>);
      Status := Div_Err_Bounds;
      if Slot <= Entities (Actor).Count then
         Act := Entities (Actor).Queue (Slot);
         Status := Div_Ok;
      end if;
   end Get_Queued_Action;

   procedure Execute_Next_Queued
     (Actor : Valid_Entity_Id; Result : out Action_Exec_Result;
      Outcome : out Combat_Outcome; Status : out I32)
   is
      E : Entity_Record renames Entities (Actor);
      Act : Queued_Action;
      Slot_Obj_Gen : U32;
   begin
      Outcome := (others => <>);
      Status := Div_Ok;
      Result := Exec_Rejected_Empty;
      if E.Count = 0 then
         return;
      end if;
      Act := E.Queue (1);
      Slot_Obj_Gen := State.Obj_Gen_At_Enqueue (Actor, 1);
      for I in 1 .. E.Count - 1 loop
         E.Queue (I) := E.Queue (I + 1);
         State.Obj_Gen_At_Enqueue (Actor, I) :=
           State.Obj_Gen_At_Enqueue (Actor, I + 1);
      end loop;
      E.Count := E.Count - 1;
      if not Is_Entity_Alive (Actor) or else Hard_CC (E.CC) then
         Result := Exec_Rejected_Caster_CC;
         return;
      end if;
      Result := Exec_Ok;
      case Act.Kind is
         when Act_Move =>
            if not Within_Range_Q16 (E.X, E.Y, Act.Center_X, Act.Center_Y, 12 * Q16_One) then
               Result := Exec_Rejected_Range;
            elsif not Segment_Clear
              (E.X, E.Y, Act.Center_X, Act.Center_Y, False, False)
            then
               Result := Exec_Rejected_Blocked;
            else
               E.X := Act.Center_X;
               E.Y := Act.Center_Y;
               Sync_Inventory (Actor, E.X, E.Y);
            end if;
         when Act_Attack | Act_Cast_Skill =>
            declare
               Skill : constant Skill_Kind :=
                 (if Act.Kind = Act_Attack then Skill_Melee_Strike else Act.Skill);
               Def : constant Skill_Def := Get_Skill_Def (Skill);
            begin
               if Act.Target_Id = 0 or else not Is_Entity_Alive (Act.Target_Id) then
                  Result := Exec_Rejected_Target;
               elsif not Within_Range_Q16
                 (E.X, E.Y, Entities (Act.Target_Id).X, Entities (Act.Target_Id).Y,
                  Def.Range_Q16)
               then
                  Result := Exec_Rejected_Range;
               elsif not Segment_Clear
                 (E.X, E.Y, Entities (Act.Target_Id).X, Entities (Act.Target_Id).Y,
                  True, False)
               then
                  Result := Exec_Rejected_Blocked;
               elsif E.Stats.Mana < Def.Mana_Cost or else E.Stats.Stamina < Def.Stamina_Cost
                 or else E.Cooldown (Skill) > 0
               then
                  Result := Exec_Rejected_Resource;
               else
                  Resolve_Attack (Actor, Act.Target_Id, Skill, Outcome, Status);
               end if;
            end;
         when Act_Use_Potion =>
            E.Stats.HP := Natural'Min (E.Stats.Max_HP, E.Stats.HP + Act.Potion_Heal);
         when Act_Throw_Object =>
            if Act.Object_Id_Ref = 0
              or else Slot_Obj_Gen /= State.Obj_Gen (Act.Object_Id_Ref)
              or else not Objects (Act.Object_Id_Ref).Alive
              or else Objects (Act.Object_Id_Ref).Loc /= Loc_Inventory
              or else Objects (Act.Object_Id_Ref).Owner_Ent /= Actor
            then
               Result := Exec_Rejected_Not_Carried;
            elsif not Within_Range_Q16
              (E.X, E.Y, Act.Center_X, Act.Center_Y, 10 * Q16_One)
            then
               Result := Exec_Rejected_Range;
            elsif not Can_Land (Act.Center_X, Act.Center_Y)
              or else not Throw_Path_Clear
                (E.X, E.Y, Act.Center_X, Act.Center_Y, Act.High_Arc)
            then
               Result := Exec_Rejected_Blocked;
            else
               Throw_Object (Actor, Act.Object_Id_Ref, Act.Center_X, Act.Center_Y,
                             Act.High_Arc, Status);
               if Status /= Div_Ok then
                  Result := (if Status = Div_Err_Bounds then Exec_Rejected_Range
                             else Exec_Rejected_Blocked);
               end if;
            end if;
         when Act_None =>
            Result := Exec_Rejected_Target;
      end case;
   end Execute_Next_Queued;

   function Is_Movable_Object (Kind : Object_Kind) return Boolean is
     (Kind /= Obj_None);

   function Is_Container_Object (Kind : Object_Kind) return Boolean is
     (Kind in Obj_Barrel | Obj_Crate | Obj_Haystack | Obj_Portable_Bed);

   function Is_Pyramid (Kind : Object_Kind) return Boolean is
     (Kind = Obj_Teleporter_Pyramid);

   function Available (Actor : Valid_Entity_Id; Obj : Valid_Object_Id)
     return Boolean is
      Node : Object_Id;
   begin
      Node := Obj;
      for Depth in 1 .. Max_Objects loop
         exit when Node = 0 or else not Objects (Node).Alive;
         if State.Obj_Lock_Tick (Node) = State.Tick
           and then State.Obj_Lock_Actor (Node) not in 0 | Actor
         then
            return False;
         end if;
         exit when Objects (Node).Loc /= Loc_Container;
         Node := Objects (Node).Parent_Obj;
      end loop;
      for Id in Valid_Object_Id loop
         if Objects (Id).Alive and then State.Obj_Lock_Tick (Id) = State.Tick
           and then State.Obj_Lock_Actor (Id) not in 0 | Actor
         then
            Node := Id;
            for Depth in 1 .. Max_Objects loop
               if Node = Obj then
                  return False;
               end if;
               exit when Node = 0 or else not Objects (Node).Alive
                 or else Objects (Node).Loc /= Loc_Container;
               Node := Objects (Node).Parent_Obj;
            end loop;
         end if;
      end loop;
      return True;
   end Available;

   function Lock_Obj (Actor : Valid_Entity_Id; Obj : Valid_Object_Id)
     return Boolean is
   begin
      if not Available (Actor, Obj) then
         return False;
      end if;
      State.Obj_Lock_Tick (Obj) := State.Tick;
      State.Obj_Lock_Actor (Obj) := Actor;
      return True;
   end Lock_Obj;

   procedure Spawn_Object
     (Id : Valid_Object_Id; Kind : Object_Kind; Weight : Natural;
      Pos_X, Pos_Y : World_Q16; Max_HP : Positive; Status : out I32) is
   begin
      if Objects (Id).Alive then
         Status := Div_Err_Duplicate;
      elsif Kind = Obj_None then
         Status := Div_Err_Invalid;
      elsif not Can_Land (Pos_X, Pos_Y) then
         Status := Div_Err_Bounds;
      else
         State.Obj_Gen (Id) := State.Obj_Gen (Id) + 1;
         Objects (Id) := (Kind => Kind, Weight => Weight, Pos_X => Pos_X,
                          Pos_Y => Pos_Y, HP => Max_HP, Max_HP => Max_HP,
                          Alive => True, others => <>);
         State.Obj_Lock_Actor (Id) := 0;
         State.Obj_Lock_Tick (Id) := 0;
         Status := Div_Ok;
      end if;
   end Spawn_Object;

   procedure Get_Object_Info
     (Id : Valid_Object_Id; Info : out Object_Info; Status : out I32) is
   begin
      Info := Objects (Id);
      Status := (if Info.Alive then Div_Ok else Div_Err_Invalid);
   end Get_Object_Info;

   --  A chain without a root within the depth bound is invalid, including cycles.
   procedure Locate
     (Id : Valid_Object_Id; X, Y : out World_Q16; Depth : out Natural;
      Status : out I32)
   is
      Node : Object_Id := Id;
   begin
      X := 0;
      Y := 0;
      Depth := 0;
      Status := Div_Err_Invalid;
      for D in 0 .. Max_Contain_Depth loop
         if Node = 0 or else not Objects (Node).Alive then
            return;
         end if;
         declare
            O : Object_Info renames Objects (Node);
         begin
            case O.Loc is
               when Loc_Container =>
                  Node := O.Parent_Obj;
               when Loc_World =>
                  X := O.Pos_X;
                  Y := O.Pos_Y;
                  Depth := D;
                  Status := Div_Ok;
                  return;
               when Loc_Inventory =>
                  if O.Owner_Ent /= 0 and then Is_Entity_Active (O.Owner_Ent) then
                     X := Entities (O.Owner_Ent).X;
                     Y := Entities (O.Owner_Ent).Y;
                     Depth := D;
                     Status := Div_Ok;
                  end if;
                  return;
            end case;
         end;
      end loop;
      Status := Div_Err_Bounds;
   end Locate;

   function Access_Status (Actor : Valid_Entity_Id; Id : Valid_Object_Id) return I32 is
      Node : Object_Id := Id;
   begin
      for D in 0 .. Max_Contain_Depth loop
         if Node = 0 or else not Objects (Node).Alive then
            return Div_Err_Invalid;
         end if;
         case Objects (Node).Loc is
            when Loc_Container =>
               Node := Objects (Node).Parent_Obj;
            when Loc_Inventory =>
               return (if Objects (Node).Owner_Ent = Actor then Div_Ok
                       else Div_Err_Invalid);
            when Loc_World =>
               return (if Within_Range_Q16
                 (Entities (Actor).X, Entities (Actor).Y,
                  Objects (Node).Pos_X, Objects (Node).Pos_Y, 2 * Q16_One)
                       and then Segment_Clear
                         (Entities (Actor).X, Entities (Actor).Y,
                          Objects (Node).Pos_X, Objects (Node).Pos_Y, True, False)
                       then Div_Ok else Div_Err_Bounds);
         end case;
      end loop;
      return Div_Err_Bounds;
   end Access_Status;

   procedure Get_Effective_World_Pos
     (Id : Valid_Object_Id; Pos_X, Pos_Y : out World_Q16; Status : out I32) is
      Depth : Natural;
   begin
      Locate (Id, Pos_X, Pos_Y, Depth, Status);
   end Get_Effective_World_Pos;

   procedure Get_Containment_Depth
     (Id : Valid_Object_Id; Depth : out Natural; Status : out I32) is
      X, Y : World_Q16;
   begin
      Locate (Id, X, Y, Depth, Status);
   end Get_Containment_Depth;

   function Ancestor_Distance (Root, Node : Valid_Object_Id) return Natural is
      P : Object_Id := Node;
   begin
      for D in 1 .. Max_Contain_Depth + 1 loop
         exit when P = 0 or else not Objects (P).Alive
           or else Objects (P).Loc /= Loc_Container;
         P := Objects (P).Parent_Obj;
         if P = Root then
            return D;
         end if;
      end loop;
      return 0;
   end Ancestor_Distance;

   function Is_Ancestor (Candidate_Anc, Node : Valid_Object_Id) return Boolean is
     (Ancestor_Distance (Candidate_Anc, Node) > 0);

   function Subtree_Height (Obj : Valid_Object_Id) return Natural is
      Height : Natural := 0;
   begin
      for Id in Valid_Object_Id loop
         Height := Natural'Max (Height, Ancestor_Distance (Obj, Id));
      end loop;
      return Height;
   end Subtree_Height;

   procedure Sync_Descendants (Root : Valid_Object_Id; X, Y : World_Q16) is
   begin
      for Id in Valid_Object_Id loop
         if Id = Root or else Is_Ancestor (Root, Id) then
            Objects (Id).Pos_X := X;
            Objects (Id).Pos_Y := Y;
         end if;
      end loop;
   end Sync_Descendants;

   procedure Drop_Entity_Inventory (Id : Valid_Entity_Id) is
   begin
      for Obj in Valid_Object_Id loop
         if Objects (Obj).Alive and then Objects (Obj).Loc = Loc_Inventory
           and then Objects (Obj).Owner_Ent = Id
         then
            Objects (Obj).Loc := Loc_World;
            Objects (Obj).Owner_Ent := 0;
            Sync_Descendants (Obj, Entities (Id).X, Entities (Id).Y);
         end if;
      end loop;
      Entities (Id).Stats.Encumbrance := 0;
   end Drop_Entity_Inventory;

   procedure Sync_Inventory (Actor : Valid_Entity_Id; X, Y : World_Q16) is
   begin
      for Id in Valid_Object_Id loop
         if Objects (Id).Alive and then Objects (Id).Loc = Loc_Inventory
           and then Objects (Id).Owner_Ent = Actor
         then
            Sync_Descendants (Id, X, Y);
         end if;
      end loop;
   end Sync_Inventory;

   function Carrier (Id : Valid_Object_Id) return Entity_Id is
      Node : Object_Id := Id;
   begin
      for D in 0 .. Max_Contain_Depth loop
         if Node = 0 or else not Objects (Node).Alive then
            return 0;
         elsif Objects (Node).Loc = Loc_Inventory then
            return Objects (Node).Owner_Ent;
         elsif Objects (Node).Loc /= Loc_Container then
            return 0;
         end if;
         Node := Objects (Node).Parent_Obj;
      end loop;
      return 0;
   end Carrier;

   function Fits (Id : Valid_Object_Id; Destination : Entity_Id) return Boolean is
      Free : Natural;
   begin
      if Destination = 0 or else Carrier (Id) = Destination then
         return True;
      end if;
      Free := Entities (Destination).Stats.Max_Encumbrance -
        Entities (Destination).Stats.Encumbrance;
      for Child in Valid_Object_Id loop
         if Objects (Child).Alive and then
           (Child = Id or else Is_Ancestor (Id, Child))
         then
            if Objects (Child).Weight > Free then
               return False;
            end if;
            Free := Free - Objects (Child).Weight;
         end if;
      end loop;
      return True;
   end Fits;

   procedure Release_Weight (Id : Valid_Object_Id) is
      Owner : constant Entity_Id := Carrier (Id);
   begin
      if Owner /= 0 then
         for Child in Valid_Object_Id loop
            if Objects (Child).Alive and then
              (Child = Id or else Is_Ancestor (Id, Child))
            then
               Entities (Owner).Stats.Encumbrance :=
                 Entities (Owner).Stats.Encumbrance -
                   Natural'Min (Entities (Owner).Stats.Encumbrance, Objects (Child).Weight);
            end if;
         end loop;
      end if;
   end Release_Weight;

   procedure Add_Weight (Id : Valid_Object_Id; Owner : Valid_Entity_Id) is
   begin
      for Child in Valid_Object_Id loop
         if Objects (Child).Alive and then
           (Child = Id or else Is_Ancestor (Id, Child))
         then
            Entities (Owner).Stats.Encumbrance :=
              Entities (Owner).Stats.Encumbrance + Objects (Child).Weight;
         end if;
      end loop;
   end Add_Weight;

   procedure Relocate
     (Actor : Valid_Entity_Id; Id : Valid_Object_Id; X, Y : World_Q16;
      To_Inventory : Boolean; Status : out I32)
   is
      O : Object_Info renames Objects (Id);
   begin
      if To_Inventory and then not Fits (Id, Actor) then
         Status := Div_Err_Bounds;
      elsif not To_Inventory and then not Can_Land (X, Y) then
         Status := Div_Err_Bounds;
      elsif not Lock_Obj (Actor, Id) then
         Status := Div_Err_Duplicate;
      else
         Release_Weight (Id);
         O.Parent_Obj := 0;
         if To_Inventory then
            Add_Weight (Id, Actor);
            O.Loc := Loc_Inventory;
            O.Owner_Ent := Actor;
            Sync_Descendants (Id, Entities (Actor).X, Entities (Actor).Y);
         else
            O.Loc := Loc_World;
            O.Owner_Ent := 0;
            Sync_Descendants (Id, X, Y);
         end if;
         Status := Div_Ok;
      end if;
   end Relocate;

   procedure Pickup_Object
     (Actor : Valid_Entity_Id; Obj : Valid_Object_Id; Status : out I32)
   is
      E : Entity_Record renames Entities (Actor);
      O : Object_Info renames Objects (Obj);
   begin
      if not Is_Entity_Alive (Actor)
        or else (Hard_CC (E.CC) and then E.CC_Ticks > 0) or else not O.Alive
        or else not Is_Movable_Object (O.Kind) or else O.Loc /= Loc_World
      then
         Status := Div_Err_Invalid;
      elsif not Within_Range_Q16 (E.X, E.Y, O.Pos_X, O.Pos_Y, 2 * Q16_One)
        or else not Segment_Clear (E.X, E.Y, O.Pos_X, O.Pos_Y, True, False)
      then
         Status := Div_Err_Bounds;
      else
         Relocate (Actor, Obj, E.X, E.Y, True, Status);
      end if;
   end Pickup_Object;

   procedure Put_In_Container
     (Actor : Valid_Entity_Id; Item, Container : Valid_Object_Id; Status : out I32)
   is
      O : Object_Info renames Objects (Item);
      X, Y : World_Q16;
      Depth : Natural;
      Owner : Entity_Id;
   begin
      Status := Div_Err_Invalid;
      if not Is_Entity_Alive (Actor)
        or else (Hard_CC (Entities (Actor).CC) and then Entities (Actor).CC_Ticks > 0)
        or else Item = Container or else not O.Alive
        or else not Is_Movable_Object (O.Kind) or else not Objects (Container).Alive
        or else not Is_Container_Object (Objects (Container).Kind)
        or else Is_Ancestor (Item, Container)
      then
         return;
      end if;
      Status := Access_Status (Actor, Item);
      if Status /= Div_Ok then
         return;
      end if;
      Status := Access_Status (Actor, Container);
      if Status /= Div_Ok then
         return;
      end if;
      Locate (Container, X, Y, Depth, Status);
      Owner := Carrier (Container);
      if Status /= Div_Ok then
         return;
      elsif Depth + 1 + Subtree_Height (Item) > Max_Contain_Depth then
         Status := Div_Err_Bounds;
      elsif not Fits (Item, Owner) then
         Status := Div_Err_Bounds;
      elsif not Available (Actor, Item) or else not Available (Actor, Container)
        or else not Lock_Obj (Actor, Item) or else not Lock_Obj (Actor, Container)
      then
         Status := Div_Err_Duplicate;
      else
         Release_Weight (Item);
         if Owner /= 0 then
            Add_Weight (Item, Owner);
         end if;
         O.Loc := Loc_Container;
         O.Parent_Obj := Container;
         O.Owner_Ent := 0;
         Sync_Descendants (Item, X, Y);
      end if;
   end Put_In_Container;

   procedure Remove_From_Container
     (Actor : Valid_Entity_Id; Item : Valid_Object_Id; To_Inventory : Boolean;
      Drop_X, Drop_Y : World_Q16; Status : out I32) is
   begin
      if not Is_Entity_Alive (Actor)
        or else (Hard_CC (Entities (Actor).CC) and then Entities (Actor).CC_Ticks > 0)
        or else not Objects (Item).Alive
        or else Objects (Item).Loc /= Loc_Container
      then
         Status := Div_Err_Invalid;
      else
         Status := Access_Status (Actor, Item);
         if Status = Div_Ok and then not To_Inventory and then
           (not Within_Range_Q16
              (Entities (Actor).X, Entities (Actor).Y, Drop_X, Drop_Y, 2 * Q16_One)
            or else not Segment_Clear
              (Entities (Actor).X, Entities (Actor).Y, Drop_X, Drop_Y, True, False))
         then
            Status := Div_Err_Bounds;
         elsif Status = Div_Ok then
            Relocate (Actor, Item, Drop_X, Drop_Y, To_Inventory, Status);
         end if;
      end if;
   end Remove_From_Container;

   procedure Resolve_Contention_Put
     (Actor_A, Actor_B : Valid_Entity_Id; Item, Container_A, Container_B : Valid_Object_Id;
      Winner : out Entity_Id; Status_A, Status_B : out I32) is
   begin
      Put_In_Container (Actor_A, Item, Container_A, Status_A);
      if Status_A = Div_Ok then
         Winner := Actor_A;
         Status_B := Div_Err_Duplicate;
      else
         if Available (Actor_B, Item) then
            Put_In_Container (Actor_B, Item, Container_B, Status_B);
         else
            Status_B := Div_Err_Duplicate;
         end if;
         Winner := (if Status_B = Div_Ok then Actor_B else 0);
      end if;
   end Resolve_Contention_Put;

   function Throw_Path_Clear
     (X0, Y0, X1, Y1 : World_Q16; High_Arc : Boolean) return Boolean
   is
   begin
      return Segment_Clear (X0, Y0, X1, Y1, True, High_Arc);
   end Throw_Path_Clear;

   procedure Throw_Object
     (Actor : Valid_Entity_Id; Obj : Valid_Object_Id; Dest_X, Dest_Y : World_Q16;
      High_Arc : Boolean; Status : out I32)
   is
      E : Entity_Record renames Entities (Actor);
      O : Object_Info renames Objects (Obj);
      X, Y : World_Q16;
   begin
      Status := Div_Err_Invalid;
      if not Is_Entity_Alive (Actor) or else (Hard_CC (E.CC) and then E.CC_Ticks > 0)
        or else not O.Alive or else not Is_Movable_Object (O.Kind)
      then
         return;
      elsif O.Loc = Loc_Inventory and then O.Owner_Ent = Actor then
         X := E.X;
         Y := E.Y;
      elsif O.Loc = Loc_World then
         X := O.Pos_X;
         Y := O.Pos_Y;
         if not Within_Range_Q16 (E.X, E.Y, X, Y, 2 * Q16_One)
           or else not Segment_Clear (E.X, E.Y, X, Y, True, False)
         then
            Status := Div_Err_Bounds;
            return;
         end if;
      else
         return;
      end if;
      if not Within_Range_Q16 (X, Y, Dest_X, Dest_Y, 10 * Q16_One) then
         Status := Div_Err_Bounds;
      elsif not Throw_Path_Clear (X, Y, Dest_X, Dest_Y, High_Arc) then
         Status := Div_Err_Invalid;
      else
         Relocate (Actor, Obj, Dest_X, Dest_Y, False, Status);
      end if;
   end Throw_Object;

   procedure Warp_To_Pyramid
     (Actor : Valid_Entity_Id; Pyramid_Obj : Valid_Object_Id; Status : out I32)
   is
      E : Entity_Record renames Entities (Actor);
      X, Y : World_Q16;
   begin
      Status := Div_Err_Invalid;
      if not Is_Entity_Alive (Actor) or else Hard_CC (E.CC)
        or else not Objects (Pyramid_Obj).Alive
        or else not Is_Pyramid (Objects (Pyramid_Obj).Kind)
      then
         return;
      end if;
      Get_Effective_World_Pos (Pyramid_Obj, X, Y, Status);
      if Status /= Div_Ok then
         return;
      elsif not Can_Land (X, Y) then
         Status := Div_Err_Bounds;
         return;
      end if;
      E.X := X;
      E.Y := Y;
      for Id in Valid_Object_Id loop
         if Objects (Id).Loc = Loc_Inventory and then Objects (Id).Owner_Ent = Actor then
            Sync_Descendants (Id, X, Y);
         end if;
      end loop;
   end Warp_To_Pyramid;

   procedure Destroy_Container
     (Container : Valid_Object_Id; Spilled_Count : out Natural; Status : out I32)
   is
      O : Object_Info renames Objects (Container);
      CX, CY, SX, SY : World_Q16;
      BX : Tile_X;
      BY : Tile_Y;
      Best : U16 := Map_Width + Map_Height;
   begin
      Spilled_Count := 0;
      Status := Div_Err_Invalid;
      if not O.Alive or else not Is_Container_Object (O.Kind) then
         return;
      end if;
      Get_Effective_World_Pos (Container, CX, CY, Status);
      if Status /= Div_Ok then
         return;
      end if;
      BX := Q16_To_Tile_X (CX);
      BY := Q16_To_Tile_Y (CY);
      SX := CX;
      SY := CY;
      --  Objects do not block tiles, so all children share the nearest landing.
      for X in Tile_X loop
         for Y in Tile_Y loop
            declare
               Distance : constant U16 := U16 (abs (X - BX) + abs (Y - BY));
            begin
               if Distance < Best and then not Is_Tile_Blocked (X, Y) then
                  Best := Distance;
                  SX := Tile_Center_Q16 (X);
                  SY := Tile_Center_Q16 (Y);
               end if;
            end;
         end loop;
      end loop;
      if Best = Map_Width + Map_Height then
         for Id in Valid_Object_Id loop
            if Objects (Id).Alive and then Objects (Id).Parent_Obj = Container then
               Status := Div_Err_Bounds;
               return;
            end if;
         end loop;
      end if;
      Release_Weight (Container);
      O.Alive := False;
      O.HP := 0;
      O.Loc := Loc_World;
      O.Parent_Obj := 0;
      O.Owner_Ent := 0;
      O.Pos_X := CX;
      O.Pos_Y := CY;
      for Id in Valid_Object_Id loop
         if Objects (Id).Alive and then Objects (Id).Parent_Obj = Container then
            Objects (Id).Loc := Loc_World;
            Objects (Id).Parent_Obj := 0;
            Objects (Id).Owner_Ent := 0;
            Sync_Descendants (Id, SX, SY);
            Spilled_Count := Spilled_Count + 1;
         end if;
      end loop;
   end Destroy_Container;

   procedure Save_Checkpoint is
   begin
      Saved_State := State;
      Has_Checkpoint := True;
   end Save_Checkpoint;

   procedure Load_Checkpoint (Status : out I32) is
   begin
      if Has_Checkpoint then
         State := Saved_State;
         Status := Div_Ok;
      else
         Status := Div_Err_Invalid;
      end if;
   end Load_Checkpoint;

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
      Used : Natural range 0 .. 63 := 0;
      Bits : U64 := 0;
   end record;

   procedure Compress (Ctx : in out Hash_Ctx) is
      use Interfaces;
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

   procedure Put_Byte (Ctx : in out Hash_Ctx; Value : U8) is
      use Interfaces;
      Slot : constant Natural := Ctx.Used / 4;
   begin
      if Ctx.Used mod 4 = 0 then
         Ctx.Words (Slot) := 0;
      end if;
      Ctx.Words (Slot) := Ctx.Words (Slot)
        or Shift_Left (U32 (Value), (3 - Ctx.Used mod 4) * 8);
      Ctx.Bits := Ctx.Bits + 8;
      if Ctx.Used = 63 then
         Compress (Ctx);
         Ctx.Used := 0;
      else
         Ctx.Used := Ctx.Used + 1;
      end if;
   end Put_Byte;

   procedure Put (Ctx : in out Hash_Ctx; Word : U32) is
      use Interfaces;
   begin
      for Index in reverse 0 .. 3 loop
         Put_Byte (Ctx, U8'Mod (Shift_Right (Word, Index * 8)));
      end loop;
   end Put;

   procedure Put_64 (Ctx : in out Hash_Ctx; Value : U64) is
      use Interfaces;
   begin
      Put (Ctx, U32 (Shift_Right (Value, 32)));
      Put (Ctx, U32'Mod (Value));
   end Put_64;

   procedure Hash_Arena (Ctx : in out Hash_Ctx; A : Arena) is
      procedure Put (Word : U32) is
      begin
         Put (Ctx, Word);
      end Put;

      procedure Put_64 (Value : U64) is
      begin
         Put_64 (Ctx, Value);
      end Put_64;
   begin
      Put (Rules_Mode_Kind'Pos (A.Mode));
      Put (Boolean'Pos (A.Scaling));
      Put_64 (A.Tick);
      Put_64 (A.RNG);
      for X in Tile_X loop
         for Y in Tile_Y loop
            Put (Tile_Kind'Pos (A.Tiles (X, Y)));
            Put (Boolean'Pos (A.Dynamic_Blocked (X, Y)));
         end loop;
      end loop;
      for E of A.Entities loop
         Put (Boolean'Pos (E.Active));
         Put (Boolean'Pos (E.Is_Player));
         Put (Archetype_Kind'Pos (E.Archetype));
         Put (U32 (E.Team));
         Put (U32'Mod (E.X));
         Put (U32'Mod (E.Y));
         Put (U32 (E.Stats.Str));
         Put (U32 (E.Stats.Dex));
         Put (U32 (E.Stats.Int));
         Put (U32 (E.Stats.Con));
         Put (U32 (E.Stats.Max_HP));
         Put (U32 (E.Stats.HP));
         Put (U32 (E.Stats.Max_Mana));
         Put (U32 (E.Stats.Mana));
         Put (U32 (E.Stats.Max_Stamina));
         Put (U32 (E.Stats.Stamina));
         Put (U32 (E.Stats.Armor));
         Put (U32 (E.Stats.Crit_Chance));
         Put (U32 (E.Stats.Level));
         Put (U32 (E.Stats.XP));
         Put (U32 (E.Stats.Encumbrance));
         Put (U32 (E.Stats.Max_Encumbrance));
         for R of E.Stats.Resists loop
            Put (U32'Mod (R));
         end loop;
         Put (Status_Kind'Pos (E.CC));
         Put (U32 (E.CC_Ticks));
         Put (U32 (E.Immunity));
         Put (U32 (E.Refresh_Count));
         Put (U32 (E.DR_Window));
         for T of E.Cooldown loop
            Put (U32 (T));
         end loop;
         for T of E.Threat loop
            Put (U32 (T));
         end loop;
         Put (U32 (E.Count));
         for I in 1 .. E.Count loop
            declare
               Act : Queued_Action renames E.Queue (I);
            begin
               Put (Queued_Action_Kind'Pos (Act.Kind));
               Put (U32 (Act.Target_Id));
               Put (U32 (Act.Object_Id_Ref));
               Put (Skill_Kind'Pos (Act.Skill));
               Put (U32'Mod (Act.Center_X));
               Put (U32'Mod (Act.Center_Y));
               Put (U32 (Act.AoE_Radius_Q16));
               Put (U32 (Act.Potion_Heal));
               Put (Boolean'Pos (Act.High_Arc));
            end;
         end loop;
      end loop;
      for O of A.Objects loop
         Put (Object_Kind'Pos (O.Kind));
         Put (Container_Location_Kind'Pos (O.Loc));
         Put (U32 (O.Parent_Obj));
         Put (U32 (O.Owner_Ent));
         Put (U32'Mod (O.Pos_X));
         Put (U32'Mod (O.Pos_Y));
         Put (U32 (O.HP));
         Put (U32 (O.Max_HP));
         Put (U32 (O.Weight));
         Put (Boolean'Pos (O.Alive));
      end loop;
      for Id in Valid_Object_Id loop
         Put_64 (A.Obj_Lock_Tick (Id));
         Put (U32 (A.Obj_Lock_Actor (Id)));
         Put (A.Obj_Gen (Id));
      end loop;
      for E in Valid_Entity_Id loop
         if A.Entities (E).Active then
            for I in 1 .. A.Entities (E).Count loop
               Put (A.Obj_Gen_At_Enqueue (E, I));
            end loop;
         end if;
      end loop;

      if A.Nightmare then
         Put (16#4E494748#);  --  NIGH
         Put (1);
      end if;
   end Hash_Arena;

   procedure Compute_Digest (Digest : out SHA256_Digest) is
      use Interfaces;
      Ctx : Hash_Ctx;
      Message_Bits : U64;
      Cursor : Natural := 0;
   begin
      Put (Ctx, 16#44495652#);  --  DIVR
      Hash_Arena (Ctx, State);
      Put_Byte (Ctx, U8 (Boolean'Pos (Has_Checkpoint)));
      if Has_Checkpoint then
         Hash_Arena (Ctx, Saved_State);
      end if;
      Message_Bits := Ctx.Bits;
      Put_Byte (Ctx, 16#80#);
      while Ctx.Used /= 56 loop
         Put_Byte (Ctx, 0);
      end loop;
      Put_64 (Ctx, Message_Bits);
      for Word of Ctx.Hash loop
         for Index in reverse 0 .. 3 loop
            Digest.Bytes (Cursor) := U8'Mod (Shift_Right (Word, Index * 8));
            Cursor := Cursor + 1;
         end loop;
      end loop;
   end Compute_Digest;
end Divinity.Rules;
