with Interfaces;

package Divinity with Pure is
   subtype U8 is Interfaces.Unsigned_8;
   subtype U16 is Interfaces.Unsigned_16;
   subtype U32 is Interfaces.Unsigned_32;
   subtype U64 is Interfaces.Unsigned_64;
   subtype I16 is Interfaces.Integer_16;
   subtype I32 is Interfaces.Integer_32;
   subtype I64 is Interfaces.Integer_64;

   type Byte_Array is array (Natural range <>) of U8
     with Convention => C, Component_Size => 8;
   subtype SHA_Bytes is Byte_Array (0 .. 31);
   subtype Q16_16 is I32;

   ABI_Version : constant U32 := 1;
   Max_Players : constant := 4;
   Max_Audio_Events : constant := 8;
   subtype Player_Index is Natural range 0 .. Max_Players - 1;

   Div_Ok              : constant I32 := 0;
   Div_Err_Invalid     : constant I32 := 1;
   Div_Err_Bounds      : constant I32 := 2;
   Div_Err_Version     : constant I32 := 3;
   Div_Err_Unsupported : constant I32 := 4;
   Div_Err_Checksum    : constant I32 := 5;
   Div_Err_Duplicate   : constant I32 := 6;
   Div_Err_Internal    : constant I32 := 7;

   Campaign_DD1        : constant U32 := 1;
   Campaign_BD         : constant U32 := 2;
   Campaign_LMK_Museum : constant U32 := 3;
   Campaign_Rift       : constant U32 := 4;

   Rule_Classic         : constant U32 := 0;
   Rule_Modern_Balance  : constant U32 := 1;
   Rule_Randomizer      : constant U32 := 2;
   Rule_Endless_Rift    : constant U32 := 4;
   Rule_Nightmare       : constant U32 := 8;
   Rule_Mask            : constant U32 := 15;

   type SHA256_Digest is record
      Bytes : SHA_Bytes;
   end record with Convention => C, Alignment => 1;
   for SHA256_Digest'Size use 256;
   for SHA256_Digest use record
      Bytes at 0 range 0 .. 255;
   end record;
   pragma Compile_Time_Error (SHA256_Digest'Size /= 256, "SHA256_Digest size");
end Divinity;
