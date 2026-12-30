"""Compiles unity/Editor/AviZip.cs on its own and trades zips with Python's zipfile in both directions."""
import os, shutil, subprocess, tempfile, zipfile
root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
d = tempfile.mkdtemp()
noise = os.urandom(300000)
with zipfile.ZipFile(d + "/in.zip", "w") as z:
    z.writestr("a/ünï.txt", "hello" * 999, zipfile.ZIP_DEFLATED)
    z.writestr("noise.bin", noise, zipfile.ZIP_STORED)
shutil.copy(root + "/unity/Editor/AviZip.cs", d)
open(d + "/t.csproj", "w").write('<Project Sdk="Microsoft.NET.Sdk"><PropertyGroup><OutputType>Exe</OutputType><TargetFramework>net8.0</TargetFramework></PropertyGroup></Project>')
open(d + "/P.cs", "w").write("""using AviCreator; class P { static void Main() { using var r = new AviZipReader("in.zip"); using var w = new AviZipWriter("out.zip"); foreach (var n in r.Names) w.Add(n, r.Get(n), n.EndsWith("txt")); w.Add("empty", new byte[0], true); w.Finish(); } }""")
subprocess.run(["dotnet", "run"], cwd=d, check=True)
z = zipfile.ZipFile(d + "/out.zip")
assert z.testzip() is None and z.read("a/ünï.txt") == b"hello" * 999 and z.read("noise.bin") == noise and z.read("empty") == b""
assert z.getinfo("a/ünï.txt").compress_size < 999
print("zip OK")
