using ACadSharp;
using ACadSharp.Entities;
using ACadSharp.Exceptions;
using ACadSharp.IO;

// loupe-dwg drawing.dwg
//
// Writes the drawing to standard output as DXF. On standard error, one line for each kind of
// thing that could not be carried over: "lost TYPE COUNT". Exits with 0, or 3 for a version
// of DWG it does not know, or 1 for a file it cannot read.
if (args.Length != 1)
{
    Console.Error.WriteLine("usage: loupe-dwg drawing.dwg");
    return 2;
}

try
{
    var document = DwgReader.Read(args[0]);

    var lost = new SortedDictionary<string, int>();
    foreach (var block in document.BlockRecords)
    {
        foreach (var entity in block.Entities)
        {
            if (entity is not UnknownEntity) continue;
            var name = entity.ObjectName is { Length: > 0 } known ? known : "object";
            lost[name] = lost.GetValueOrDefault(name) + 1;
        }
    }

    // Since 2007 a DXF is UTF-8, so no name is lost to a code page.
    document.Header.Version = ACadVersion.AC1032;
    var written = new MemoryStream();
    using (var writer = new DxfWriter(written, document, false)) writer.Write();

    foreach (var (name, count) in lost) Console.Error.WriteLine($"lost {name.Replace(' ', '_')} {count}");
    using var output = Console.OpenStandardOutput();
    output.Write(written.ToArray()); // the writer has closed it, which leaves its contents
    output.Flush();
    return 0;
}
catch (CadNotSupportedException)
{
    return 3;
}
catch (Exception error)
{
    Console.Error.WriteLine(error.Message);
    return 1;
}
