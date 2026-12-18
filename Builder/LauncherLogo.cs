using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.IO;
using System.IO.Compression;

namespace NitroBuilder
{
    internal static class LauncherLogo
    {
        private const uint LogoId = 0x13152632; // data/Graphics/Menu/MainMenuLogo.png
        private const string LogoSha = "b30a8e50eb4fdd89559e5f03d0a6e76cbd085808db44544b04fcc9563e046a06";

        internal static string Export(string source, string output, Run run)
        {
            byte[] data;
            using (var file = Run.Open(source))
            {
                if (run.Hash(file) != Run.IpaSha) throw new InvalidDataException("Unexpected IPA fingerprint.");
                file.Position = 0;
                using (var archive = new ZipArchive(file, ZipArchiveMode.Read, true, Run.Utf8))
                    data = run.ReadEntry(archive.GetEntry("Payload/CBNK2.app/data.vfs"), 80 << 20);
            }
            if (data.Length < 12 || BitConverter.ToUInt32(data, 0) != 0x53465546)
                throw new InvalidDataException("Expected the original FUFS archive.");
            int count = BitConverter.ToInt32(data, 8);
            if (count != 787 || data.Length < 12 + count * 12)
                throw new InvalidDataException("Unexpected game resource index.");
            int offset = 0, length = 0;
            for (int i = 12; i < 12 + count * 12; i += 12)
            {
                if (BitConverter.ToUInt32(data, i + 4) != LogoId) continue;
                if (offset != 0) throw new InvalidDataException("Duplicate title logo resource.");
                offset = BitConverter.ToInt32(data, i);
                length = BitConverter.ToInt32(data, i + 8);
            }
            if (offset < 12 + count * 12 || length <= 0 || length > data.Length || offset > data.Length - length)
                throw new InvalidDataException("Original title logo is missing or out of bounds.");
            using (var png = new MemoryStream(data, offset, length, false))
            {
                if (run.Hash(png) != LogoSha) throw new InvalidDataException("Unexpected title logo fingerprint.");
                png.Position = 0;
                using (var original = new Bitmap(png))
                using (var scaled = new Bitmap(566, 346, PixelFormat.Format32bppArgb))
                using (var attributes = new ImageAttributes())
                {
                    if (original.Width != 283 || original.Height != 173)
                        throw new InvalidDataException("Unexpected title logo size.");
                    using (var canvas = Graphics.FromImage(scaled))
                    {
                        canvas.CompositingMode = CompositingMode.SourceCopy;
                        canvas.InterpolationMode = InterpolationMode.HighQualityBicubic;
                        canvas.PixelOffsetMode = PixelOffsetMode.Half;
                        attributes.SetWrapMode(WrapMode.TileFlipXY);
                        canvas.DrawImage(original, new Rectangle(0, 0, scaled.Width, scaled.Height), 0, 0,
                            original.Width, original.Height, GraphicsUnit.Pixel, attributes);
                    }
                    using (var file = new FileStream(output, FileMode.CreateNew)) scaled.Save(file, ImageFormat.Png);
                }
            }
            run.Log("Original title logo SHA-256 " + LogoSha);
            run.Log("Generated launcher logo SHA-256 " + run.HashFile(output));
            return output;
        }
    }
}
