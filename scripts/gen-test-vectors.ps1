<#
.SYNOPSIS
  Generates the MicPick protocol v1 test vectors (protocol/test-vectors).

.DESCRIPTION
  This is a third, independent implementation of the frame encoding in protocol/PROTOCOL.md.
  It does not share code with the C++ or Kotlin implementations. Both of those must decode
  every vector to the listed fields and re-encode them to identical bytes.

  Output:
    protocol/test-vectors/<name>.bin   one complete frame per file
    protocol/test-vectors/vectors.txt  name<TAB>type<TAB>field=value<TAB>...  (UTF-8, LF)
      - integers are decimal (u64 unsigned, i32 may be negative)
      - strings are raw UTF-8 text (no TAB / LF)
      - byte arrays are written as hex:<lowercase hex>
#>
[CmdletBinding()]
param(
    [string]$OutDir = (Join-Path $PSScriptRoot '..\protocol\test-vectors')
)
$ErrorActionPreference = 'Stop'

# ---------- CRC-32/ISO-HDLC ----------
$script:CrcTable = [uint32[]]::new(256)
for ($i = 0; $i -lt 256; $i++) {
    [uint32]$c = $i
    for ($k = 0; $k -lt 8; $k++) {
        if ($c -band 1) { $c = [uint32](0xEDB88320u -bxor ($c -shr 1)) } else { $c = [uint32]($c -shr 1) }
    }
    $script:CrcTable[$i] = $c
}
function Get-Crc32([byte[]]$Data) {
    [uint32]$crc = 0xFFFFFFFFu
    foreach ($b in $Data) { $crc = [uint32]($script:CrcTable[($crc -bxor $b) -band 0xFF] -bxor ($crc -shr 8)) }
    return [uint32]($crc -bxor 0xFFFFFFFFu)
}
if ((Get-Crc32 ([Text.Encoding]::ASCII.GetBytes('123456789'))) -ne 0xCBF43926u) { throw 'CRC self-test failed' }

# ---------- field encoders (little-endian) ----------
function U8($v)  { ,[byte[]]@([byte]$v) }
function U16($v) { ,[BitConverter]::GetBytes([uint16]$v) }
function U32($v) { ,[BitConverter]::GetBytes([uint32]$v) }
function I32($v) { ,[BitConverter]::GetBytes([int32]$v) }
function U64($v) { ,[BitConverter]::GetBytes([uint64]$v) }
function Str([string]$s) {
    $b = [Text.Encoding]::UTF8.GetBytes($s)
    if ($b.Length -gt 255) { throw "string too long: $s" }
    ,([byte[]](@([byte]$b.Length) + $b))
}
function HexBytes([string]$hex) {
    $out = [byte[]]::new($hex.Length / 2)
    for ($i = 0; $i -lt $out.Length; $i++) { $out[$i] = [Convert]::ToByte($hex.Substring($i * 2, 2), 16) }
    ,$out
}

function New-Frame([byte]$Type, [byte[]]$Payload) {
    $hdr = [byte[]]@(0x4D, 0x50, 0x01, $Type) + [BitConverter]::GetBytes([uint16]$Payload.Length)
    $body = [byte[]]($hdr + $Payload)
    ,[byte[]]($body + [BitConverter]::GetBytes((Get-Crc32 $body)))
}

# Each field: @(name, kind, value). Kinds: u8 u16 u32 i32 u64 str hex
$vectors = @(
    @{ name='hello';        type=0x01; fields=@(
        @('session_id','u64',[uint64]0x0123456789ABCDEF), @('codec_mask','u32',1), @('rate_mask','u32',15),
        @('device_name','str','Pixel 8 Pro'), @('app_version','str','0.2.0')) }
    @{ name='hello_utf8';   type=0x01; fields=@(
        @('session_id','u64',[uint64]::MaxValue), @('codec_mask','u32',3), @('rate_mask','u32',9),
        # "Телефон Ü" built from code points so this file's encoding does not matter
        @('device_name','str',(-join ([char[]](0x0422,0x0435,0x043B,0x0435,0x0444,0x043E,0x043D,0x20,0x00DC)))),
        @('app_version','str','')) }
    @{ name='hello_ack';    type=0x02; fields=@(
        @('status','u8',0), @('codec_mask','u32',1), @('rate_mask','u32',15),
        @('server_name','str','DESKTOP-01'), @('app_version','str','0.2.0')) }
    @{ name='stream_start'; type=0x03; fields=@(
        @('stream_id','u16',7), @('codec','u8',0), @('channels','u8',1), @('sample_rate','u32',48000),
        @('frame_samples','u16',480), @('bitrate','u32',768000), @('profile','u8',2), @('source','u8',1)) }
    @{ name='stream_start_ack'; type=0x04; fields=@(@('stream_id','u16',7), @('status','u8',3)) }
    @{ name='stream_stop';  type=0x05; fields=@(@('stream_id','u16',65535), @('reason','u8',2)) }
    @{ name='control';      type=0x06; fields=@(@('command','u8',3), @('arg','u8',1)) }
    @{ name='audio';        type=0x10; fields=@(
        @('stream_id','u16',7), @('seq','u32',[uint32]::MaxValue), @('capture_time_ns','u64',[uint64]123456789012345),
        @('sample_count','u16',4), @('data','hex','0100ffff0080ff7f')) }
    @{ name='ping';         type=0x20; fields=@(@('ping_id','u32',42), @('t1','u64',[uint64]1000000000)) }
    @{ name='pong';         type=0x21; fields=@(
        @('ping_id','u32',42), @('t1','u64',[uint64]1000000000), @('t2','u64',[uint64]::MaxValue), @('t3','u64',[uint64]5)) }
    @{ name='stats';        type=0x30; fields=@(
        @('stream_id','u16',7), @('packets_received','u32',1000), @('packets_lost','u32',3),
        @('bytes_per_sec','u32',98600), @('latency_us','i32',-1), @('rtt_us','u32',12000), @('buffer_ms','u16',0)) }
    @{ name='bye';          type=0x7E; fields=@(,@('reason','u8',3)) }   # leading comma keeps a 1-element array of arrays
    @{ name='error';        type=0x7F; fields=@(@('code','u16',5), @('message','str','bad frame')) }
)

New-Item -ItemType Directory -Force $OutDir | Out-Null
$manifest = [Text.StringBuilder]::new()
foreach ($v in $vectors) {
    $payload = [Collections.Generic.List[byte]]::new()
    $line = @($v.name, ('0x{0:X2}' -f $v.type))
    foreach ($f in $v.fields) {
        $fname, $kind, $val = $f
        switch ($kind) {
            'u8'  { $payload.AddRange((U8 $val));  $line += "$fname=$val" }
            'u16' { $payload.AddRange((U16 $val)); $line += "$fname=$val" }
            'u32' { $payload.AddRange((U32 $val)); $line += "$fname=$val" }
            'i32' { $payload.AddRange((I32 $val)); $line += "$fname=$val" }
            'u64' { $payload.AddRange((U64 $val)); $line += "$fname=$([uint64]$val)" }
            'str' { $payload.AddRange((Str $val)); $line += "$fname=$val" }
            'hex' { $payload.AddRange((HexBytes $val)); $line += "$fname=hex:$val" }
            default { throw "unknown kind $kind" }
        }
    }
    $frame = New-Frame ([byte]$v.type) $payload.ToArray()
    [IO.File]::WriteAllBytes((Join-Path $OutDir "$($v.name).bin"), $frame)
    [void]$manifest.Append(($line -join "`t")).Append("`n")
    Write-Host ("{0,-18} {1,4} bytes" -f $v.name, $frame.Length)
}
[IO.File]::WriteAllText((Join-Path $OutDir 'vectors.txt'), $manifest.ToString(), [Text.UTF8Encoding]::new($false))
Write-Host "Wrote $($vectors.Count) vectors to $((Resolve-Path $OutDir).Path)"
