using System.Runtime.InteropServices;
using System.Text;
using Iced.Intel;

// usage:
//   imports <exe>
//   calls <exe> <ImportName> [before] [after]
//   strref <exe> <string> [before] [after]
//   dis <exe> <hexVA> <count>
var mode = args[0];
if (mode == "lang")
{
    // lang <FCxxx.BIN> [filter]: list the strings of a text table with their index and file offset
    var d = File.ReadAllBytes(args[1]);
    int pos = 0, idx = 0;
    while (pos < d.Length)
    {
        int e = pos; while (e < d.Length && d[e] != 0) e++;
        if (e == pos && e + 1 < d.Length && d[e + 1] == 0) { Console.WriteLine($"end of strings at {pos:X} ({idx} strings), file size {d.Length:X}"); break; }
        var s = Encoding.Latin1.GetString(d, pos, e - pos);
        if (args.Length < 3 || s.Contains(args[2], StringComparison.OrdinalIgnoreCase)) Console.WriteLine($"{idx,5} {pos:X5} {s}");
        pos = e + 1; idx++;
    }
    return;
}
if (mode == "bigf")
{
    // bigf <file.ALL> [outdir]: list (and extract) an EA BIGF archive, RefPack-compressed or not
    var d = Ea.Load(args[1]);
    Console.WriteLine($"{args[1]}: {d.Length:X} bytes {(Ea.IsRefPack(File.ReadAllBytes(args[1])) ? "(RefPack)" : "")}");
    foreach (var (name, off, size) in Ea.Bigf(d))
    {
        Console.WriteLine($"  {off:X8} {size,8:X} {name}");
        if (args.Length > 2)
        {
            var p = Path.Combine(args[2], name.Replace('\\', '_').Replace('/', '_'));
            Directory.CreateDirectory(args[2]); File.WriteAllBytes(p, d[off..(off + size)]);
        }
    }
    return;
}
if (mode == "fsh2bmp")
{
    // fsh2bmp <file.fsh> <outdir>: decode every image of an EA FSH (SHPI) to 32-bit BMP
    var d = File.ReadAllBytes(args[1]);
    Directory.CreateDirectory(args[2]);
    foreach (var img in Fsh.Read(d))
    {
        var p = Path.Combine(args[2], $"{Path.GetFileNameWithoutExtension(args[1])}_{img.Name}.bmp");
        Fsh.WriteBmp(p, img.W, img.H, img.Argb);
        Console.WriteLine($"{img.Name} type {img.Type:X2} {img.W}x{img.H} -> {p}");
    }
    return;
}
if (mode == "stamp")
{
    // stamp <ALL> <member.fsh> <out.ALL> <text> <x> <y> <px> [preview.bmp]
    // Draws small text into an image of an EA BIGF archive (8-bit palette or 16-bit RGB565), e.g. the
    // mod version in the main menu logo panel. Text is rendered with GDI (Arial, antialiased) and
    // blended into the image in its own pixel format.
    Stamp.Run(args[1], args[2], args[3], args[4], int.Parse(args[5]), int.Parse(args[6]), int.Parse(args[7]), args.Length > 8 ? args[8] : null);
    return;
}
if (mode == "mktitle")
{
    // mktitle <MODNET.ALL> <MAINMENU.ALL> <PENALTY.ALL> <out.ALL> <word> [debugdir]
    // Replaces the "modem/network" title text in every language image of mdntitl.fsh with <word>,
    // built from the original title font glyphs of "main menu", "penalty shootout" and "modem/network".
    Title.Make(args[1], args[2], args[3], args[4], args[5], args.Length > 6 ? args[6] : null);
    return;
}
if (mode == "pack")
{
    // pack <launcher.exe> <out.exe> <full|patch> <manifest>   (format: mod/net/pak.h)
    // manifest lines:  raw  <relpath> <file> [x]                  our file / game file
    //                  diff <relpath> <original> <modified> [x]   same-size changes (refpack originals are unpacked first)
    //                  orig <relpath> [x]                         player's original file
    Pak.Build(args[1], args[2], args[3], args[4]);
    return;
}
if (mode == "unref")
{
    // unref <in> <out>: decompress RefPack
    File.WriteAllBytes(args[2], Ea.Load(args[1]));
    return;
}
if (mode == "langpatch")
{
    // langpatch <srcdir> <dstdir> <patchfile>: rewrite FC<LANG>.BIN text tables.
    // patchfile (UTF-8) lines: <index> <LANG> <new text>   (# comments); files are Latin-1, size stays the same.
    var patches = new Dictionary<string, Dictionary<int, string>>();
    foreach (var raw in File.ReadAllLines(args[3], Encoding.UTF8))
    {
        var line = raw.TrimEnd(); if (line.TrimStart().StartsWith("#") || line.Trim() == "") continue;
        var f = line.Split(' ', 3, StringSplitOptions.RemoveEmptyEntries);
        if (!patches.TryGetValue(f[1], out var d)) patches[f[1]] = d = new();
        d[int.Parse(f[0])] = f[2];
    }
    foreach (var (lang, map) in patches)
    {
        var src = File.ReadAllBytes(Path.Combine(args[1], $"FC{lang}.BIN"));
        var strs = new List<byte[]>(); int pos = 0;
        while (pos < src.Length)
        {
            int e = pos; while (e < src.Length && src[e] != 0) e++;
            if (e == pos && e + 1 < src.Length && src[e + 1] == 0) break;
            strs.Add(src[pos..e]); pos = e + 1;
        }
        foreach (var (idx, text) in map) strs[idx] = Encoding.Latin1.GetBytes(text);
        var outb = new byte[src.Length]; int o = 0;
        foreach (var s in strs) { if (o + s.Length + 2 > outb.Length) throw new Exception($"FC{lang}.BIN: texts too long"); s.CopyTo(outb, o); o += s.Length + 1; }
        File.WriteAllBytes(Path.Combine(args[2], $"FC{lang}.BIN"), outb);
        Console.WriteLine($"FC{lang}.BIN: {map.Count} texts changed, {strs.Count} strings, {outb.Length - o} bytes free");
    }
    return;
}
var pe = new Pe(File.ReadAllBytes(args[1]));

switch (mode)
{
    case "imports":
        foreach (var (dll, name, iat) in pe.Imports) Console.WriteLine($"{iat:X8} {dll}!{name}");
        break;
    case "calls":
    {
        var iat = pe.Imports.First(i => i.name == args[2]).iat;
        int before = args.Length > 3 ? int.Parse(args[3]) : 40, after = args.Length > 4 ? int.Parse(args[4]) : 60;
        foreach (var va in pe.FindRefs(iat)) { Console.WriteLine($"===== ref to {args[2]} at {va:X8}"); pe.Dis(va - (uint)before, before + after); }
        break;
    }
    case "strref":
    {
        var bytes = Encoding.ASCII.GetBytes(args[2] + "\0");
        int before = args.Length > 3 ? int.Parse(args[3]) : 40, after = args.Length > 4 ? int.Parse(args[4]) : 60;
        foreach (var sva in pe.FindBytes(bytes))
        {
            Console.WriteLine($"## string at {sva:X8}");
            foreach (var va in pe.FindRefs(sva)) { Console.WriteLine($"===== ref at {va:X8}"); pe.Dis(va - (uint)before, before + after); }
        }
        break;
    }
    case "callers":
    {
        uint target = Convert.ToUInt32(args[2], 16);
        int before = args.Length > 3 ? int.Parse(args[3]) : 0, after = args.Length > 4 ? int.Parse(args[4]) : 0;
        for (int i = 0; i + 5 <= pe.D.Length; i++)
        {
            if (pe.D[i] != 0xE8 && pe.D[i] != 0xE9) continue;
            uint va = pe.VaOfOff(i); if (va == 0) continue;
            if (va + 5 + BitConverter.ToUInt32(pe.D, i + 1) == target)
            {
                Console.WriteLine($"===== {(pe.D[i] == 0xE8 ? "call" : "jmp")} at {va:X8}");
                if (before + after > 0) pe.Dis(va - (uint)before, before + after);
            }
        }
        break;
    }
    case "apply":
    {
        // apply <original.exe> <out.exe> <patchfile>
        // patchfile lines: <VA hex | @fileoffset hex> <expected hex> <new hex>   # comment
        int count = 0;
        foreach (var raw in File.ReadAllLines(args[3]))
        {
            var line = raw.Split('#')[0].Trim(); if (line == "") continue;
            var f = line.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
            long off = f[0].StartsWith("@") ? Convert.ToInt64(f[0][1..], 16) : pe.Off(Convert.ToUInt32(f[0], 16) - pe.ImageBase);
            var exp = Convert.FromHexString(f[1]); var neu = Convert.FromHexString(f[2]);
            if (exp.Length != neu.Length) throw new Exception($"{f[0]}: expected/new length differ");
            var cur = pe.D.AsSpan((int)off, exp.Length).ToArray();
            if (!cur.SequenceEqual(exp)) throw new Exception($"{f[0]}: expected {f[1]} found {Convert.ToHexString(cur)} (is this the original exe?)");
            neu.CopyTo(pe.D, off); count++;
        }
        File.WriteAllBytes(args[2], pe.D);
        Console.WriteLine($"applied {count} patches -> {args[2]}");
        break;
    }
    case "patch":
    {
        // patch <in> <out> VA=expectedHex:newHex ...
        foreach (var spec in args.Skip(3))
        {
            var p1 = spec.Split('='); var p2 = p1[1].Split(':');
            uint va = Convert.ToUInt32(p1[0], 16); var exp = Convert.FromHexString(p2[0]); var neu = Convert.FromHexString(p2[1]);
            long off = pe.Off(va - pe.ImageBase);
            var cur = pe.D.AsSpan((int)off, exp.Length).ToArray();
            if (cur.SequenceEqual(neu)) { Console.WriteLine($"{va:X8} already patched"); continue; }
            if (!cur.SequenceEqual(exp)) throw new Exception($"{va:X8}: expected {p2[0]} found {Convert.ToHexString(cur)}");
            neu.CopyTo(pe.D, off); Console.WriteLine($"{va:X8} (file 0x{off:X}) {p2[0]} -> {p2[1]}");
        }
        File.WriteAllBytes(args[2], pe.D);
        break;
    }
    case "info":
    {
        int peo = BitConverter.ToInt32(pe.D, 0x3C);
        Console.WriteLine($"ImageBase={pe.ImageBase:X8} Entry={pe.ImageBase + BitConverter.ToUInt32(pe.D, peo + 24 + 16):X8} Checksum={BitConverter.ToUInt32(pe.D, peo + 24 + 64):X8}");
        foreach (var s in pe.Secs)
        {
            // count trailing zero bytes in raw data
            int end = (int)(s.raw + s.rsize) - 1, z = 0; while (end - z >= s.raw && pe.D[end - z] == 0) z++;
            int chOff = 0; for (int i = 0; i < pe.Secs.Count; i++) if (pe.Secs[i].name == s.name) chOff = i;
            Console.WriteLine($"{s.name,-8} va={pe.ImageBase + s.va:X8} vsize={s.vsize:X} raw={s.raw:X} rsize={s.rsize:X} trailingZeros={z:X}");
        }
        break;
    }
    case "dis":
        pe.Dis(Convert.ToUInt32(args[2], 16), int.Parse(args[3]));
        break;
    case "dd":
    {
        // dd <exe> <hexVA> <count>: dump dwords, showing strings they point to
        uint a = Convert.ToUInt32(args[2], 16);
        for (int i = 0; i < int.Parse(args[3]); i++)
        {
            uint va = a + (uint)i * 4, v = BitConverter.ToUInt32(pe.D, (int)pe.Off(va - pe.ImageBase));
            Console.WriteLine($"{va:X8} {v:X8} {pe.StrAt(v)}");
        }
        break;
    }
    case "refs":
    {
        // refs <exe> <hexVA> [before] [after]: places that contain this VA as a dword
        uint t = Convert.ToUInt32(args[2], 16);
        int before = args.Length > 3 ? int.Parse(args[3]) : 0, after = args.Length > 4 ? int.Parse(args[4]) : 0;
        foreach (var va in pe.FindRefs(t)) { Console.WriteLine($"===== ref at {va:X8}"); if (before + after > 0) pe.Dis(va - (uint)before, before + after); }
        break;
    }
    case "str":
    {
        // str <exe> <hexVA> <count>: dump consecutive C strings
        uint a = Convert.ToUInt32(args[2], 16);
        for (int i = 0; i < int.Parse(args[3]); i++)
        {
            long o = pe.Off(a - pe.ImageBase); int e = (int)o; while (pe.D[e] != 0) e++;
            Console.WriteLine($"{a:X8} {Encoding.Latin1.GetString(pe.D, (int)o, e - (int)o)}");
            a += (uint)(e - o + 1);
        }
        break;
    }
}

record FshImage(string Name, int Type, int W, int H, int PixOff, int PalOff, uint[] Argb, uint[] Pal);

static class Fsh
{
    // SHPI: "SHPI", size, count, dir id; then count x (4-char name, offset). Image block: type byte,
    // 3-byte offset to the next block (0 = last), w, h, cx, cy, px, py; then pixels; attached blocks
    // (palette type 0x2A=ARGB32, 0x24=RGB24, 0x22=6-bit VGA) follow via the next-offset chain.
    public static List<FshImage> Read(byte[] d)
    {
        var list = new List<FshImage>();
        int n = BitConverter.ToInt32(d, 8);
        for (int k = 0; k < n; k++)
        {
            string name = Encoding.ASCII.GetString(d, 16 + k * 8, 4);
            int off = BitConverter.ToInt32(d, 20 + k * 8);
            int type = d[off], w = BitConverter.ToUInt16(d, off + 4), h = BitConverter.ToUInt16(d, off + 6);
            int pix = off + 16;
            uint[] pal = null; int palOff = -1;
            for (int b = off; ;)
            {
                int next = d[b + 1] | d[b + 2] << 8 | d[b + 3] << 16;
                if (next == 0) break;
                b += next;
                int t = d[b];
                if (t == 0x2A || t == 0x24 || t == 0x22)
                {
                    int cnt = BitConverter.ToUInt16(d, b + 4); pal = new uint[256]; palOff = b;
                    for (int i = 0; i < cnt && i < 256; i++)
                        pal[i] = t == 0x2A ? BitConverter.ToUInt32(d, b + 16 + i * 4)
                               : t == 0x24 ? 0xFF000000u | (uint)d[b + 16 + i * 3 + 2] << 16 | (uint)d[b + 16 + i * 3 + 1] << 8 | d[b + 16 + i * 3]
                               : 0xFF000000u | (uint)(d[b + 16 + i * 3] << 2) << 16 | (uint)(d[b + 17 + i * 3] << 2) << 8 | (uint)(d[b + 18 + i * 3] << 2);
                }
            }
            var argb = new uint[w * h];
            for (int i = 0; i < w * h; i++)
                argb[i] = type switch
                {
                    0x7B => pal != null ? pal[d[pix + i]] : 0xFF000000u | (uint)(d[pix + i] * 0x010101),
                    0x7D => BitConverter.ToUInt32(d, pix + i * 4),
                    0x78 => Rgb565(BitConverter.ToUInt16(d, pix + i * 2)),
                    _ => 0xFFFF00FF,
                };
            list.Add(new FshImage(name, type, w, h, pix, palOff, argb, pal));
        }
        return list;
    }

    static uint Rgb565(ushort v) => 0xFF000000u | (uint)((v >> 11) * 255 / 31) << 16 | (uint)(((v >> 5) & 63) * 255 / 63) << 8 | (uint)((v & 31) * 255 / 31);

    public static void WriteBmp(string path, int w, int h, uint[] argb)
    {
        using var f = new BinaryWriter(File.Create(path));
        int size = 54 + w * h * 4;
        f.Write((ushort)0x4D42); f.Write(size); f.Write(0); f.Write(54);
        f.Write(40); f.Write(w); f.Write(-h); f.Write((ushort)1); f.Write((ushort)32); f.Write(0); f.Write(w * h * 4); f.Write(2835); f.Write(2835); f.Write(0); f.Write(0);
        foreach (var px in argb) f.Write(px | 0xFF000000u);
    }
}

static class Stamp
{
    static class G
    {
        [StructLayout(LayoutKind.Sequential)] public struct BITMAPINFOHEADER
        {
            public int biSize, biWidth, biHeight; public short biPlanes, biBitCount; public int biCompression, biSizeImage, biXPelsPerMeter, biYPelsPerMeter, biClrUsed, biClrImportant;
        }
        [StructLayout(LayoutKind.Sequential)] public struct BITMAPINFO { public BITMAPINFOHEADER bmiHeader; public uint bmiColors; }
        [DllImport("user32.dll")] public static extern IntPtr GetDC(IntPtr h);
        [DllImport("user32.dll")] public static extern int ReleaseDC(IntPtr h, IntPtr dc);
        [DllImport("gdi32.dll")] public static extern IntPtr CreateCompatibleDC(IntPtr dc);
        [DllImport("gdi32.dll")] public static extern bool DeleteDC(IntPtr dc);
        [DllImport("gdi32.dll")] public static extern IntPtr SelectObject(IntPtr dc, IntPtr o);
        [DllImport("gdi32.dll")] public static extern bool DeleteObject(IntPtr o);
        [DllImport("gdi32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr CreateFontW(int h, int w, int esc, int orient, int weight, uint italic, uint underline, uint strike, uint charset, uint outPrec, uint clipPrec, uint quality, uint pitch, string face);
        [DllImport("gdi32.dll")] public static extern IntPtr CreateDIBSection(IntPtr dc, ref BITMAPINFO bmi, uint usage, out IntPtr bits, IntPtr sect, uint off);
        [DllImport("gdi32.dll", CharSet = CharSet.Unicode)] public static extern bool TextOutW(IntPtr dc, int x, int y, string s, int n);
        [DllImport("gdi32.dll")] public static extern int SetBkMode(IntPtr dc, int mode);
        [DllImport("gdi32.dll")] public static extern uint SetTextColor(IntPtr dc, uint col);
        [DllImport("gdi32.dll")] public static extern bool GdiFlush();
    }

    // white text on black, 32-bit top-down DIB; returns alpha (0..255) per pixel in a w x h box
    static byte[,] Render(string text, int px, out int tw, out int th)
    {
        int w = 240, h = 40;
        IntPtr screen = G.GetDC(IntPtr.Zero), dc = G.CreateCompatibleDC(screen);
        var bmi = new G.BITMAPINFO();
        bmi.bmiHeader.biSize = Marshal.SizeOf<G.BITMAPINFOHEADER>();
        bmi.bmiHeader.biWidth = w; bmi.bmiHeader.biHeight = -h; bmi.bmiHeader.biPlanes = 1; bmi.bmiHeader.biBitCount = 32;
        IntPtr bits;
        IntPtr bmp = G.CreateDIBSection(dc, ref bmi, 0, out bits, IntPtr.Zero, 0);
        var zeros = new byte[w * h * 4]; Marshal.Copy(zeros, 0, bits, zeros.Length);
        IntPtr old = G.SelectObject(dc, bmp);
        IntPtr font = G.CreateFontW(-px, 0, 0, 0, 700, 1, 0, 0, 0, 0, 0, 4 /*ANTIALIASED_QUALITY*/, 0, "Arial");
        IntPtr oldFont = G.SelectObject(dc, font);
        G.SetBkMode(dc, 1 /*TRANSPARENT*/); G.SetTextColor(dc, 0x00FFFFFF);
        G.TextOutW(dc, 0, 0, text, text.Length);
        G.GdiFlush();
        var raw = new byte[w * h * 4]; Marshal.Copy(bits, raw, 0, raw.Length);
        int x0 = w, x1 = -1, y0 = h, y1 = -1;
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++)
        {
            int i = (y * w + x) * 4; if (raw[i] == 0 && raw[i + 1] == 0 && raw[i + 2] == 0) continue;
            if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y;
        }
        G.SelectObject(dc, oldFont); G.SelectObject(dc, old); G.DeleteObject(font); G.DeleteObject(bmp); G.DeleteDC(dc); G.ReleaseDC(IntPtr.Zero, screen);
        if (x1 < x0) { tw = 1; th = 1; return new byte[1, 1]; }
        tw = x1 - x0 + 1; th = y1 - y0 + 1;
        var a = new byte[tw, th];
        for (int y = 0; y < th; y++) for (int x = 0; x < tw; x++)
        {
            int i = ((y + y0) * w + (x + x0)) * 4;
            a[x, y] = (byte)Math.Max(raw[i], Math.Max(raw[i + 1], raw[i + 2]));
        }
        return a;
    }

    public static void Run(string allPath, string member, string outPath, string text, int x, int y, int px, string? preview)
    {
        var all = Ea.Load(allPath);
        int fshOff = -1, fshSize = 0;
        foreach (var (n, o, s) in Ea.Bigf(all)) if (n == member) { fshOff = o; fshSize = s; break; }
        if (fshOff < 0) throw new Exception($"{member} not found in {allPath}");
        var fsh = all[fshOff..(fshOff + fshSize)];
        var img = Fsh.Read(fsh).FirstOrDefault() ?? throw new Exception("no image in " + member);
        int w = img.W, h = img.H;
        var a = Render(text, px, out int tw, out int th);
        var pix = (uint[])img.Argb.Clone();
        // shadow (1 px down-right), then the text in white
        for (int pass = 0; pass < 2; pass++)
            for (int yy = 0; yy < th; yy++) for (int xx = 0; xx < tw; xx++)
            {
                float al = a[xx, yy] / 255f * (pass == 0 ? 0.75f : 1f);
                if (al <= 0.01f) continue;
                int dx = x + xx + (pass == 0 ? 1 : 0), dy = y + yy + (pass == 0 ? 1 : 0);
                if (dx < 0 || dx >= w || dy < 0 || dy >= h) continue;
                uint b = pix[dy * w + dx];
                int tr = pass == 0 ? 0 : 255, tg = pass == 0 ? 0 : 255, tb = pass == 0 ? 0 : 255;
                int r = (int)(al * tr + (1 - al) * (b >> 16 & 255)), g = (int)(al * tg + (1 - al) * (b >> 8 & 255)), bl = (int)(al * tb + (1 - al) * (b & 255));
                pix[dy * w + dx] = 0xFF000000u | (uint)r << 16 | (uint)g << 8 | (uint)bl;
            }
        if (img.Pal != null && img.Type == 0x7B)
        {
            for (int i = 0; i < w * h; i++)
            {
                if (pix[i] == img.Argb[i]) continue;
                int best = 0, bd = int.MaxValue;
                for (int k = 0; k < 256; k++)
                {
                    uint p = img.Pal[k];
                    int dr = (int)(p >> 16 & 255) - (int)(pix[i] >> 16 & 255), dg = (int)(p >> 8 & 255) - (int)(pix[i] >> 8 & 255), db = (int)(p & 255) - (int)(pix[i] & 255);
                    int dd = dr * dr * 3 + dg * dg * 4 + db * db * 2;
                    if (dd < bd) { bd = dd; best = k; }
                }
                all[fshOff + img.PixOff + i] = (byte)best;
                pix[i] = img.Pal[best];
            }
        }
        else if (img.Type == 0x7B)
        {
            for (int i = 0; i < w * h; i++) if (pix[i] != img.Argb[i]) all[fshOff + img.PixOff + i] = (byte)(pix[i] >> 16 & 255);
        }
        else if (img.Type == 0x78)
        {
            for (int i = 0; i < w * h; i++)
            {
                if (pix[i] == img.Argb[i]) continue;
                uint c = pix[i]; int r5 = (int)((c >> 16 & 255) * 31 / 255), g6 = (int)((c >> 8 & 255) * 63 / 255), b5 = (int)((c & 255) * 31 / 255);
                ushort v = (ushort)(r5 << 11 | g6 << 5 | b5);
                all[fshOff + img.PixOff + i * 2] = (byte)(v & 255); all[fshOff + img.PixOff + i * 2 + 1] = (byte)(v >> 8);
            }
        }
        else throw new Exception($"image type {img.Type:X} not supported");
        File.WriteAllBytes(outPath, all);
        if (preview != null) Fsh.WriteBmp(preview, w, h, pix);
        Console.WriteLine($"{member}: stamped \"{text}\" ({tw}x{th} at {x},{y}) -> {outPath}");
    }
}

static class Title
{
    const int Zone = 46;                 // title text lives in rows 0..Zone-1
    record Glyph(char C, List<(int x, int y, float a)> Px, int W);   // x from bbox left, y relative to baseline

    static int Min3(uint c) => Math.Min((int)(c >> 16 & 255), Math.Min((int)(c >> 8 & 255), (int)(c & 255)));
    static float Alpha(uint c) => Math.Clamp((Min3(c) - 45) / 200f, 0f, 1f);

    static byte[] FileIn(byte[] all, string name, out int off)
    {
        foreach (var (n, o, s) in Ea.Bigf(all)) if (n == name) { off = o; return all[o..(o + s)]; }
        throw new Exception($"{name} not found");
    }

    // connected bright components in the title zone, i-dots merged with their stem, left to right
    static List<List<(int x, int y)>> Components(FshImage img, int minX)
    {
        int w = img.W, h = Math.Min(img.H, Zone);
        // eroded bright mask: thin bar outlines disappear, letter strokes stay
        bool B(int x, int y) => x >= 0 && y >= 0 && x < w && y < img.H && Min3(img.Argb[y * w + x]) >= 150;
        bool Core(int x, int y) => B(x, y) && B(x - 1, y) && B(x + 1, y) && B(x, y - 1) && B(x, y + 1);
        var seen = new bool[w * h]; var comps = new List<List<(int x, int y)>>();
        for (int y = 0; y < h; y++)
            for (int x = minX; x < w; x++)
            {
                if (seen[y * w + x] || !Core(x, y)) continue;
                var c = new List<(int, int)>(); var st = new Stack<(int, int)>(); st.Push((x, y)); seen[y * w + x] = true;
                while (st.Count > 0)
                {
                    var (px, py) = st.Pop(); c.Add((px, py));
                    for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++)
                    {
                        int nx = px + dx, ny = py + dy;
                        if (nx < minX || ny < 0 || nx >= w || ny >= h || seen[ny * w + nx] || !Core(nx, ny)) continue;
                        seen[ny * w + nx] = true; st.Push((nx, ny));
                    }
                }
                if (c.Count >= 4) comps.Add(c);
            }
        comps.Sort((a, b) => a.Min(p => p.x).CompareTo(b.Min(p => p.x)));
        for (int i = 0; i + 1 < comps.Count; i++)                 // merge dot above stem (i)
        {
            var a = comps[i]; var b = comps[i + 1];
            int acx = (a.Min(p => p.x) + a.Max(p => p.x)) / 2, bcx = (b.Min(p => p.x) + b.Max(p => p.x)) / 2;
            bool stacked = a.Max(p => p.y) < b.Min(p => p.y) || b.Max(p => p.y) < a.Min(p => p.y);
            if (stacked && Math.Abs(acx - bcx) <= 6) { a.AddRange(b); comps.RemoveAt(i + 1); i--; }
        }
        comps.RemoveAll(c => c.Max(p => p.y) - c.Min(p => p.y) < 10);   // bar outline bits, not letters
        return comps;
    }

    static int Baseline(List<List<(int x, int y)>> comps, string letters)
    {
        var ys = new List<int>();
        for (int i = 0; i < comps.Count; i++) if (!"pyjgq/".Contains(letters[i])) ys.Add(comps[i].Max(p => p.y));
        ys.Sort(); return ys[ys.Count / 2];
    }

    static void Learn(Dictionary<char, Glyph> lib, List<int> gaps, FshImage img, string word, int minX)
    {
        string letters = word.Replace(" ", "");
        var comps = Components(img, minX);
        if (comps.Count != letters.Length) throw new Exception($"'{word}': {comps.Count} components for {letters.Length} letters: " + string.Join(" ", comps.Select(c => $"[{c.Min(p => p.x)}-{c.Max(p => p.x)},{c.Min(p => p.y)}-{c.Max(p => p.y)} n{c.Count}]")));
        int bl = Baseline(comps, letters);
        for (int i = 0; i < comps.Count; i++)
        {
            var c = comps[i]; int x0 = c.Min(p => p.x), x1 = c.Max(p => p.x), y0 = c.Min(p => p.y), y1 = c.Max(p => p.y);
            var core = new HashSet<(int, int)>(c);
            var px = new List<(int, int, float)>();
            for (int y = Math.Max(0, y0 - 3); y <= Math.Min(img.H - 1, y1 + 3); y++)
                for (int x = x0 - 3; x <= x1 + 3; x++)
                {
                    bool near = false;
                    for (int dy = -3; dy <= 3 && !near; dy++) for (int dx = -3; dx <= 3 && !near; dx++) near = core.Contains((x + dx, y + dy));
                    float a = Alpha(img.Argb[y * img.W + x]);
                    if (near && a > 0.02f) px.Add((x - x0, y - bl, a));
                }
            if (!lib.ContainsKey(letters[i])) lib[letters[i]] = new Glyph(letters[i], px, x1 - x0 + 1);
            if (i + 1 < comps.Count && word.IndexOf(' ') != i + 1 - 0) gaps.Add(comps[i + 1].Min(p => p.x) - x1);
        }
    }

    public static void Make(string modnet, string mainmenu, string penalty, string outAll, string word, string dbg)
    {
        var mn = Ea.Load(modnet); var mm = Ea.Load(mainmenu); var pn = Ea.Load(penalty);
        var lib = new Dictionary<char, Glyph>(); var gaps = new List<int>();
        Learn(lib, gaps, Fsh.Read(FileIn(mm, "menutitl.fsh", out _)).First(i => i.Name == "titl"), "main menu", 326);
        Learn(lib, gaps, Fsh.Read(FileIn(pn, "pentitle.fsh", out _)).First(i => i.Name == "titl"), "penalty shootout", 200);
        Learn(lib, gaps, Fsh.Read(FileIn(mn, "mdntitl.fsh", out _)).First(i => i.Name == "titl"), "modem/network", 200);
        gaps.Sort(); int gap = gaps[gaps.Count / 2];
        Console.WriteLine($"glyphs: {new string(lib.Keys.OrderBy(c => c).ToArray())}, letter gap {gap}");

        var fshBytes = FileIn(mn, "mdntitl.fsh", out int fshOff);
        foreach (var img in Fsh.Read(fshBytes))
        {
            int w = img.W, h = img.H;
            var old = Components(img, 150);
            int textL = old.Min(c => c.Min(p => p.x)), textR = old.Max(c => c.Max(p => p.x));
            var ys = old.Select(c => c.Max(p => p.y)).OrderBy(v => v).ToList(); int bl = ys[ys.Count / 2];
            // 1. erase old text: mask = bright pixels in the text area, dilated; refill from the same row further left
            var mask = new bool[w * h];
            for (int y = 0; y < Math.Min(h, Zone); y++)
                for (int x = textL - 3; x < w; x++)
                    if (Alpha(img.Argb[y * w + x]) > 0.02f)
                        for (int dy = -2; dy <= 2; dy++) for (int dx = -2; dx <= 2; dx++)
                        {
                            int nx = x + dx, ny = y + dy;
                            if (nx >= 0 && nx < w && ny >= 0 && ny < h) mask[ny * w + nx] = true;
                        }
            var px = (uint[])img.Argb.Clone();
            int period = textR - textL + 8;
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++)
                {
                    if (!mask[y * w + x]) continue;
                    int sx = x - period; while (sx >= 0 && mask[y * w + sx]) sx -= 7;
                    if (sx < 0) { sx = x; while (sx > 0 && mask[y * w + sx]) sx--; }
                    px[y * w + x] = img.Argb[y * w + sx];
                }
            // 2. lay out the new word right-aligned at the old text's right edge, same baseline
            int total = word.Sum(c => lib[c].W) + gap * (word.Length - 1);
            int x0 = textR - total + 1;
            foreach (var ch in word)
            {
                var g = lib[ch];
                foreach (var (gx, gy, a) in g.Px)
                {
                    int x = x0 + gx, y = bl + gy;
                    if (x < 0 || x >= w || y < 0 || y >= h) continue;
                    uint b = px[y * w + x];
                    int r = (int)(a * 255 + (1 - a) * (b >> 16 & 255)), gg = (int)(a * 255 + (1 - a) * (b >> 8 & 255)), bb = (int)(a * 255 + (1 - a) * (b & 255));
                    px[y * w + x] = 0xFF000000u | (uint)r << 16 | (uint)gg << 8 | (uint)bb;
                }
                x0 += g.W + gap;
            }
            // 3. back to the image's own palette
            for (int i = 0; i < w * h; i++)
            {
                if (px[i] == img.Argb[i]) continue;
                int best = 0, bd = int.MaxValue;
                for (int k = 0; k < 256; k++)
                {
                    uint p = img.Pal[k];
                    int dr = (int)(p >> 16 & 255) - (int)(px[i] >> 16 & 255), dg = (int)(p >> 8 & 255) - (int)(px[i] >> 8 & 255), db = (int)(p & 255) - (int)(px[i] & 255);
                    int dd = dr * dr * 3 + dg * dg * 4 + db * db * 2;
                    if (dd < bd) { bd = dd; best = k; }
                }
                mn[fshOff + img.PixOff + i] = (byte)best;
                px[i] = img.Pal[best];
            }
            if (dbg != null) { Directory.CreateDirectory(dbg); Fsh.WriteBmp(Path.Combine(dbg, $"title_{img.Name}.bmp"), w, h, px); }
            Console.WriteLine($"{img.Name}: old text x {textL}..{textR}, baseline {bl}");
        }
        File.WriteAllBytes(outAll, mn);
    }
}

static class Pak
{
    static readonly uint[] Tab = Enumerable.Range(0, 256).Select(i => { uint c = (uint)i; for (int k = 0; k < 8; k++) c = (c & 1) != 0 ? 0xEDB88320u ^ (c >> 1) : c >> 1; return c; }).ToArray();
    public static uint Crc(byte[] d) { uint c = 0xFFFFFFFFu; foreach (var b in d) c = Tab[(c ^ b) & 0xFF] ^ (c >> 8); return c ^ 0xFFFFFFFFu; }

    public static void Build(string launcher, string outExe, string modeName, string manifest)
    {
        int mode = modeName == "full" ? 0 : 1;
        using var o = new MemoryStream();
        o.Write(File.ReadAllBytes(launcher));
        var entries = new List<(string name, byte kind, byte flags, long off, int dsize, int size, uint ocrc, uint rcrc)>();
        long total = 0;
        foreach (var raw in File.ReadAllLines(manifest))
        {
            var line = raw.Trim(); if (line == "" || line.StartsWith("#")) continue;
            var f = line.Split('|');                       // fields separated by '|' (paths contain spaces)
            string kind = f[0], rel = f[1].ToLowerInvariant().Replace('/', '\\');
            byte flags = (byte)(f.Last() == "x" ? 1 : 0);
            long off = o.Position;
            if (kind == "raw")
            {
                var d = File.ReadAllBytes(f[2]); o.Write(d);
                entries.Add((rel, 0, flags, off, d.Length, d.Length, 0, Crc(d))); total += d.Length;
            }
            else if (kind == "diff")
            {
                var a = File.ReadAllBytes(f[2]); var b = File.ReadAllBytes(f[3]);
                if (Ea.IsRefPack(a)) { a = Ea.Unpack(a); flags |= 2; }
                if (Ea.IsRefPack(b)) b = Ea.Unpack(b);
                if (a.Length != b.Length) throw new Exception($"{rel}: diff needs equal sizes ({a.Length} vs {b.Length})");
                var runs = new MemoryStream();
                for (int i = 0; i < a.Length;)
                {
                    if (a[i] == b[i]) { i++; continue; }
                    int s = i, same = 0;
                    while (i < a.Length && same < 8) { same = a[i] == b[i] ? same + 1 : 0; i++; }   // merge runs closer than 8 bytes
                    int e = i - same;
                    runs.Write(BitConverter.GetBytes(s)); runs.Write(BitConverter.GetBytes(e - s)); runs.Write(b, s, e - s);
                }
                var d = runs.ToArray(); o.Write(d);
                entries.Add((rel, 1, flags, off, d.Length, b.Length, Crc(a), Crc(b))); total += d.Length;
            }
            else if (kind == "orig") entries.Add((rel, 2, flags, off, 0, 0, 0, 0));
            else throw new Exception($"manifest: unknown kind '{kind}'");
        }
        var nameOffs = new List<long>();
        foreach (var e in entries) { nameOffs.Add(o.Position); o.Write(Encoding.ASCII.GetBytes(e.name)); }
        long dir = o.Position;
        for (int i = 0; i < entries.Count; i++)
        {
            var e = entries[i]; var w = new BinaryWriter(o, Encoding.ASCII, true);
            w.Write((uint)nameOffs[i]); w.Write((ushort)e.name.Length); w.Write(e.kind); w.Write(e.flags);
            w.Write((ulong)e.off); w.Write((uint)e.dsize); w.Write((uint)e.size); w.Write(e.ocrc); w.Write(e.rcrc);
        }
        var bw = new BinaryWriter(o, Encoding.ASCII, true);
        bw.Write(Encoding.ASCII.GetBytes("F98PAK01")); bw.Write((ulong)dir); bw.Write((uint)entries.Count); bw.Write((uint)mode);
        File.WriteAllBytes(outExe, o.ToArray());
        Console.WriteLine($"{outExe}: {modeName}, {entries.Count} entries, {total / 1048576.0:F1} MB data, {o.Length / 1048576.0:F1} MB total");
    }
}

static class Ea
{
    public static bool IsRefPack(byte[] d) => d.Length > 5 && (d[1] == 0xFB) && (d[0] & 0x3E) == 0x10;

    public static byte[] Load(string path)
    {
        var d = File.ReadAllBytes(path);
        return IsRefPack(d) ? Unpack(d) : d;
    }

    // EA RefPack (QFS) decompression
    public static byte[] Unpack(byte[] s)
    {
        int flags = (s[0] << 8) | s[1], i = 2;
        bool big = (flags & 0x8000) != 0; int szlen = big ? 4 : 3;
        if ((flags & 0x0100) != 0) i += szlen;                 // compressed size present
        int size = 0; for (int k = 0; k < szlen; k++) size = (size << 8) | s[i++];
        var o = new byte[size]; int op = 0;
        while (i < s.Length)
        {
            int b0 = s[i], plain, len = 0, off = 0;
            if (b0 < 0x80) { int b1 = s[i + 1]; i += 2; plain = b0 & 3; len = ((b0 & 0x1C) >> 2) + 3; off = ((b0 & 0x60) << 3) + b1 + 1; }
            else if (b0 < 0xC0) { int b1 = s[i + 1], b2 = s[i + 2]; i += 3; plain = b1 >> 6; len = (b0 & 0x3F) + 4; off = ((b1 & 0x3F) << 8) + b2 + 1; }
            else if (b0 < 0xE0) { int b1 = s[i + 1], b2 = s[i + 2], b3 = s[i + 3]; i += 4; plain = b0 & 3; len = ((b0 & 0x0C) << 6) + b3 + 5; off = ((b0 & 0x10) << 12) + (b1 << 8) + b2 + 1; }
            else if (b0 < 0xFC) { i++; plain = ((b0 & 0x1F) << 2) + 4; }
            else { i++; plain = b0 & 3; for (int k = 0; k < plain; k++) o[op++] = s[i++]; break; }
            for (int k = 0; k < plain; k++) o[op++] = s[i++];
            for (int k = 0; k < len; k++, op++) o[op] = o[op - off];
        }
        if (op != size) Console.Error.WriteLine($"warning: unpacked {op:X} of {size:X} bytes");
        return o;
    }

    // BIGF / BIG4 archive directory: big-endian count at 8, entries from 16: offset, size, name\0
    public static IEnumerable<(string name, int off, int size)> Bigf(byte[] d)
    {
        int be(int p) => (d[p] << 24) | (d[p + 1] << 16) | (d[p + 2] << 8) | d[p + 3];
        int n = be(8), p = 16;
        for (int k = 0; k < n; k++)
        {
            int off = be(p), size = be(p + 4); p += 8;
            int e = p; while (d[e] != 0) e++;
            var name = Encoding.ASCII.GetString(d, p, e - p); p = e + 1;
            yield return (name, off, size);
        }
    }
}

class Pe
{
    public byte[] D; public uint ImageBase;
    public List<(uint va, uint vsize, uint raw, uint rsize, string name)> Secs = new();
    public List<(string dll, string name, uint iat)> Imports = new();
    public Pe(byte[] d)
    {
        D = d; int pe = BitConverter.ToInt32(d, 0x3C); int nsec = BitConverter.ToUInt16(d, pe + 6);
        int optSize = BitConverter.ToUInt16(d, pe + 20); int opt = pe + 24; ImageBase = BitConverter.ToUInt32(d, opt + 28);
        int sh = opt + optSize;
        for (int i = 0; i < nsec; i++)
        {
            int o = sh + i * 40;
            Secs.Add((BitConverter.ToUInt32(d, o + 12), BitConverter.ToUInt32(d, o + 8), BitConverter.ToUInt32(d, o + 20), BitConverter.ToUInt32(d, o + 16), Encoding.ASCII.GetString(d, o, 8).TrimEnd('\0')));
        }
        uint impRva = BitConverter.ToUInt32(d, opt + 96 + 8);
        for (int o = (int)Off(impRva); ; o += 20)
        {
            uint oft = BitConverter.ToUInt32(d, o), nameRva = BitConverter.ToUInt32(d, o + 12), ft = BitConverter.ToUInt32(d, o + 16);
            if (nameRva == 0) break;
            string dll = CStr(Off(nameRva)); uint thunk = oft != 0 ? oft : ft;
            for (int k = 0; ; k++)
            {
                uint t = BitConverter.ToUInt32(d, (int)Off(thunk) + k * 4); if (t == 0) break;
                string nm = (t & 0x80000000) != 0 ? "#" + (t & 0xFFFF) : CStr(Off(t) + 2);
                Imports.Add((dll, nm, ImageBase + ft + (uint)k * 4));
            }
        }
    }
    public long Off(uint rva) { foreach (var s in Secs) if (rva >= s.va && rva < s.va + Math.Max(s.vsize, s.rsize)) return rva - s.va + s.raw; throw new Exception($"rva {rva:X}"); }
    public uint VaOfOff(long off) { foreach (var s in Secs) if (off >= s.raw && off < s.raw + s.rsize) return (uint)(off - s.raw + s.va + ImageBase); return 0; }
    public string StrAt(uint va)
    {
        if (va < ImageBase) return "";
        long o; try { o = Off(va - ImageBase); } catch { return ""; }
        int e = (int)o; while (e < D.Length && D[e] != 0 && D[e] >= 32 && D[e] < 127) e++;
        return e < D.Length && D[e] == 0 && e - o >= 3 ? "\"" + Encoding.ASCII.GetString(D, (int)o, e - (int)o) + "\"" : "";
    }
    string CStr(long o) { int e = (int)o; while (D[e] != 0) e++; return Encoding.ASCII.GetString(D, (int)o, e - (int)o); }
    public IEnumerable<uint> FindBytes(byte[] b)
    {
        for (int i = 0; i + b.Length <= D.Length; i++)
        {
            int j = 0; while (j < b.Length && D[i + j] == b[j]) j++;
            if (j == b.Length) yield return VaOfOff(i);
        }
    }
    public IEnumerable<uint> FindRefs(uint target)
    {
        var b = BitConverter.GetBytes(target);
        for (int i = 0; i + 4 <= D.Length; i++)
            if (D[i] == b[0] && D[i + 1] == b[1] && D[i + 2] == b[2] && D[i + 3] == b[3]) yield return VaOfOff(i);
    }
    public void Dis(uint va, int bytes)
    {
        long off = Off(va - ImageBase);
        var reader = new ByteArrayCodeReader(D, (int)off, bytes);
        var dec = Iced.Intel.Decoder.Create(32, reader, va);
        var fmt = new IntelFormatter();
        var sb = new StringOutput();
        while (dec.IP < va + (ulong)bytes)
        {
            var ins = dec.Decode();
            fmt.Format(ins, sb);
            var hex = BitConverter.ToString(D, (int)(off + (long)(ins.IP - va)), ins.Length).Replace("-", "");
            Console.WriteLine($"  {ins.IP:X8} {hex,-20} {sb.ToStringAndReset()}");
        }
    }
}
