Add-Type -AssemblyName System.Drawing
function Read-ReplayImage([string]$Path) {
    $bitmap=[Drawing.Bitmap]::new($Path)
    try {
        if ($bitmap.Width -ne 1280 -or $bitmap.Height -ne 720) { throw "Unexpected image dimensions $Path" }
        $rect=[Drawing.Rectangle]::new(0,0,1280,720)
        $bits=$bitmap.LockBits($rect,[Drawing.Imaging.ImageLockMode]::ReadOnly,[Drawing.Imaging.PixelFormat]::Format32bppArgb)
        try {
            if ($bits.Stride -ne 5120) { throw "Unexpected pitch $Path" }
            $bytes=[byte[]]::new(720*5120)
            [Runtime.InteropServices.Marshal]::Copy($bits.Scan0,$bytes,0,$bytes.Length)
            return ,$bytes
        } finally { $bitmap.UnlockBits($bits) }
    } finally { $bitmap.Dispose() }
}
