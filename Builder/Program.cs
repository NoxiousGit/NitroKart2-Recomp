using System;
using System.IO;
using System.Text;
using System.Threading;
using System.Windows.Forms;

[assembly: System.Reflection.AssemblyTitle("Nitro Kart 2 Recomp Builder 1.2")]
[assembly: System.Reflection.AssemblyProduct("Nitro Kart 2 Recomp Builder 1.2")]
[assembly: System.Reflection.AssemblyVersion("1.2.0.0")]
[assembly: System.Reflection.AssemblyFileVersion("1.2.0.0")]

namespace NitroBuilder
{
    internal static class Actions
    {
        internal static string Explain(Exception error, bool french)
        {
            var local = error as LocalError;
            if (local != null) return french ? local.French : local.Message;
            if (error is UnauthorizedAccessException)
                return french ? "Accès refusé au fichier ou dossier." : "Access to the file or folder was denied.";
            if (error is InvalidDataException || error is DecoderFallbackException || error is System.Xml.XmlException)
                return (french ? "Entrée invalide. " : "Invalid input. ") + error.Message;
            return error.Message;
        }
    }

    internal static class Program
    {
        [STAThread]
        private static int Main(string[] args)
        {
            AppContext.SetSwitch("Switch.System.IO.UseLegacyPathHandling", false);
            AppContext.SetSwitch("Switch.System.IO.BlockLongPaths", false);
            if (args.Length == 0 || (args.Length == 2 && args[0] == "--ui-smoke"))
            {
                Application.EnableVisualStyles();
                Application.SetCompatibleTextRenderingDefault(false);
                using (var form = new MainForm())
                {
                    if (args.Length == 2)
                        form.Shown += (sender, e) => form.BeginInvoke(new Action(async () =>
                        {
                            try { await form.Smoke(args[1]); }
                            catch (Exception ex) { File.WriteAllText(args[1] + ".error", ex.ToString()); Environment.ExitCode = 1; }
                            form.Close();
                        }));
                    Application.Run(form);
                }
                return Environment.ExitCode;
            }

            if (args.Length < 3 || args[0] != "--cli") return 64;
            bool isolated = args.Length > 3 && args[args.Length - 1] == "--isolated";
            if (isolated) Array.Resize(ref args, args.Length - 1);
            using (var log = new StreamWriter(args[2], false, Run.Utf8))
            {
                var run = new Run(CancellationToken.None, null, log);
                try
                {
                    string result;
                    switch (args[1])
                    {
                        case "validate-ipa":
                            if (args.Length != 4) return 64;
                            if (run.HashFile(args[3]) != Run.IpaSha)
                                throw new InvalidDataException("Unsupported Nitro Kart 2 IPA.");
                            result = "Nitro Kart 2 1.0.5";
                            break;
                        case "apk":
                            if (args.Length != 5) return 64;
                            result = Game.Build(args[3], args[4], run, isolated);
                            break;
                        case "export-ranges":
                            if (args.Length != 6) return 64;
                            result = BinaryPipeline.ExportRanges(args[3], args[4], args[5], run);
                            break;
                        case "launcher-logo":
                            if (args.Length != 5) return 64;
                            result = LauncherLogo.Export(args[3], args[4], run);
                            break;
                        default: return 64;
                    }
                    run.Log("RESULT " + result);
                    return 0;
                }
                catch (Exception ex) { run.Log("ERROR " + Actions.Explain(ex, false)); run.Log(ex.ToString()); return 1; }
            }
        }
    }
}
