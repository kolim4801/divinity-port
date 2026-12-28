with Divinity.FFI;

package Divinity.Core with Preelaborate is
   Snapshot_Size : constant := 232;
   subtype Snapshot_Buffer is Byte_Array (0 .. Snapshot_Size - 1);

   procedure Init (Campaign_Id, Rules_Flags : U32; Seed : U64; Status : out I32);
   procedure Reset (Seed : U64; Status : out I32);
   procedure Step_Tick
     (Inputs : FFI.Tick_Input_Batch; Render : out FFI.Render_Snapshot;
      Audio : out FFI.Audio_Event_Batch; Status : out I32);
   procedure State_SHA256 (Digest : out SHA256_Digest; Status : out I32);
   procedure Serialize (Buffer : out Snapshot_Buffer; Status : out I32);
   procedure Restore (Buffer : Snapshot_Buffer; Status : out I32);
   procedure Validate (Buffer : Snapshot_Buffer; Status : out I32);
end Divinity.Core;
