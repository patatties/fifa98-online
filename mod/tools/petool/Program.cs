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
