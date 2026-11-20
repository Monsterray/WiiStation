# Shared by dvd_image.ps1 and dvd_burn.ps1 (dot-source it): adds a directory tree to an IMAPI2FS image.
#
# Files come in through a managed IStream with 64-bit Seek and Stat (WsxFileStream). The old
# ADODB.Stream.LoadFromFile has a 32-bit Size, so a file over 2 GiB failed or was cut short.
Add-Type -TypeDefinition @"
using System; using System.IO; using System.Runtime.InteropServices; using System.Runtime.InteropServices.ComTypes;
// A read-only IStream over a FileStream: 64-bit Seek and Stat, for IMAPI2FS.
public class WsxFileStream : IStream {
    FileStream f;
    WsxFileStream(string path) { f = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read, 1 << 20); }
    public static object Open(string path) { return new WsxFileStream(path); }
    public void Read(byte[] buf, int n, IntPtr pRead) {
        int got = f.Read(buf, 0, n);
        if (pRead != IntPtr.Zero) Marshal.WriteInt32(pRead, got);
    }
    public void Seek(long off, int origin, IntPtr pPos) {
        long p = f.Seek(off, (SeekOrigin)origin);
        if (pPos != IntPtr.Zero) Marshal.WriteInt64(pPos, p);
    }
    public void Stat(out System.Runtime.InteropServices.ComTypes.STATSTG st, int flags) {
        st = new System.Runtime.InteropServices.ComTypes.STATSTG(); st.type = 2; st.cbSize = f.Length; st.grfMode = 0;
    }
    public void Clone(out IStream s) { s = new WsxFileStream(f.Name); s.Seek(f.Position, 0, IntPtr.Zero); }
    public void Write(byte[] b, int n, IntPtr p) { throw new NotSupportedException(); }
    public void SetSize(long n) { throw new NotSupportedException(); }
    public void CopyTo(IStream dst, long n, IntPtr pr, IntPtr pw) { throw new NotSupportedException(); }
    public void Commit(int f) { }
    public void Revert() { }
    public void LockRegion(long o, long n, int t) { }
    public void UnlockRegion(long o, long n, int t) { }
}
"@

# Add-DvdTree DIRECTORY_ITEM SOURCE_PATH: every file of SOURCE_PATH, and every folder with its contents, recursively.
# Returns the number of bytes of files added.
function Add-DvdTree($dirItem, [string]$src) {
    $bytes = [int64]0
    foreach ($e in Get-ChildItem -LiteralPath $src) {
        if ($e.PSIsContainer) {
            $dirItem.AddDirectory($e.Name)
            $bytes += Add-DvdTree $dirItem.Item($e.Name) $e.FullName
        } else {
            $dirItem.AddFile($e.Name, [WsxFileStream]::Open($e.FullName))
            $bytes += $e.Length
        }
    }
    return $bytes
}
