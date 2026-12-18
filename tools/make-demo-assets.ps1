# Generates the sample assets used by demo mode (config/demo.h) for README screenshots:
# an abstract wallpaper, an album cover, an avatar and a few sample "recent" files.
# Everything is drawn procedurally here, so the screenshots contain no third-party artwork.
# Output: %LOCALAPPDATA%\Ada\demo
param([int]$Width = 1920, [int]$Height = 1080)
$ErrorActionPreference = 'Stop'
$out = Join-Path $env:LOCALAPPDATA 'Ada\demo'
New-Item -ItemType Directory -Force $out, (Join-Path $out 'files') | Out-Null

Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;

public static class DemoArt {
    static double Clamp(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
    static double Smooth(double e0, double e1, double x) { double t = Clamp((x - e0) / (e1 - e0)); return t * t * (3 - 2 * t); }

    static Bitmap Render(int w, int h, Func<double, double, double[]> shade) {
        var bmp = new Bitmap(w, h, PixelFormat.Format32bppArgb);
        var data = bmp.LockBits(new Rectangle(0, 0, w, h), ImageLockMode.WriteOnly, PixelFormat.Format32bppArgb);
        var px = new byte[data.Stride * h];
        var rnd = new Random(7);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                double[] c = shade((x + 0.5) / w, (y + 0.5) / h);
                double n = (rnd.NextDouble() - 0.5) * 2.0 / 255.0; // dither: no banding in soft gradients
                int i = y * data.Stride + x * 4;
                px[i] = (byte)(Clamp(c[2] + n) * 255);
                px[i + 1] = (byte)(Clamp(c[1] + n) * 255);
                px[i + 2] = (byte)(Clamp(c[0] + n) * 255);
                px[i + 3] = (byte)(c.Length > 3 ? Clamp(c[3]) * 255 : 255);
            }
        Marshal.Copy(px, 0, data.Scan0, px.Length);
        bmp.UnlockBits(data);
        return bmp;
    }

    static void Add(double[] c, double r, double g, double b, double a) { c[0] += r * a; c[1] += g * a; c[2] += b * a; }

    // Deep night-blue base with soft violet / magenta / amber light and flowing ribbons.
    public static void Wallpaper(string path, int w, int h) {
        double aspect = (double)w / h;
        Render(w, h, (u, v) => {
            double x = u * aspect, y = v;
            var c = new double[] { 0.035 + 0.05 * v, 0.04 + 0.03 * v, 0.11 + 0.06 * (1 - v) };
            Func<double, double, double, double> blob = (cx, cy, r) => {
                double dx = x - cx * aspect, dy = y - cy; return Math.Exp(-(dx * dx + dy * dy) / (r * r));
            };
            Add(c, 0.42, 0.20, 0.85, 0.75 * blob(0.18, 0.30, 0.42));
            Add(c, 0.95, 0.30, 0.55, 0.55 * blob(0.62, 0.78, 0.38));
            Add(c, 1.00, 0.58, 0.28, 0.60 * blob(0.88, 0.95, 0.30));
            Add(c, 0.15, 0.55, 0.85, 0.35 * blob(0.95, 0.15, 0.35));
            for (int k = 0; k < 4; k++) {
                double yc = 0.50 + 0.09 * k + 0.07 * Math.Sin(u * 5.2 + k * 1.3) + 0.03 * Math.Sin(u * 11.0 + k);
                double width = 0.020 + 0.012 * k;
                double band = Math.Exp(-Math.Pow((y - yc) / width, 2));
                double glow = Math.Exp(-Math.Pow((y - yc) / (width * 4.5), 2));
                double[][] cols = { new[] { 1.0, 0.62, 0.38 }, new[] { 0.98, 0.40, 0.62 }, new[] { 0.62, 0.40, 0.98 }, new[] { 0.35, 0.65, 1.0 } };
                double fade = Smooth(-0.05, 0.35, u) * (1 - 0.5 * Smooth(0.7, 1.05, u));
                Add(c, cols[k][0], cols[k][1], cols[k][2], (0.55 * band + 0.18 * glow) * fade);
            }
            double vig = 1 - 0.35 * Math.Pow(Math.Sqrt((u - 0.5) * (u - 0.5) + (v - 0.5) * (v - 0.5)) * 1.3, 2);
            for (int i = 0; i < 3; i++) c[i] = 1 - Math.Exp(-c[i] * 1.25 * vig); // soft tone map
            return c;
        }).Save(path, ImageFormat.Png);
    }

    // Sunset over layered hills: matches the demo accent colour #FF8A4C.
    public static void Cover(string path, int s) {
        Render(s, s, (u, v) => {
            var c = new double[] { 1.0 - 0.10 * v, 0.42 + 0.30 * (1 - v), 0.45 - 0.20 * v };
            double dx = u - 0.5, dy = v - 0.58, d = Math.Sqrt(dx * dx + dy * dy);
            double sun = 1 - Smooth(0.165, 0.175, d), halo = Math.Exp(-d * d / 0.03);
            Add(c, 1.0, 0.90, 0.55, 0.35 * halo);
            if (sun > 0) { c[0] = c[0] * (1 - sun) + 1.0 * sun; c[1] = c[1] * (1 - sun) + 0.86 * sun; c[2] = c[2] * (1 - sun) + 0.55 * sun; }
            double[][] hill = { new[] { 0.55, 0.20, 0.38 }, new[] { 0.36, 0.12, 0.32 }, new[] { 0.20, 0.07, 0.22 } };
            for (int k = 0; k < 3; k++) {
                double top = 0.66 + 0.09 * k + 0.035 * Math.Sin(u * (6 + 2 * k) + k * 2.1);
                double m = Smooth(top - 0.004, top + 0.004, v);
                for (int i = 0; i < 3; i++) c[i] = c[i] * (1 - m) + hill[k][i] * m;
            }
            return c;
        }).Save(path, ImageFormat.Png);
    }

    // Gradient disc with a white initial.
    public static void Avatar(string path, int s) {
        var bmp = Render(s, s, (u, v) => {
            double dx = u - 0.5, dy = v - 0.5;
            double a = 1 - Smooth(0.49, 0.5, Math.Sqrt(dx * dx + dy * dy));
            return new double[] { 0.30 + 0.25 * u, 0.55 + 0.20 * v, 0.95, a };
        });
        using (var g = Graphics.FromImage(bmp)) {
            g.TextRenderingHint = System.Drawing.Text.TextRenderingHint.AntiAliasGridFit;
            using (var f = new Font("Segoe UI Semibold", s * 0.42f, GraphicsUnit.Pixel))
            using (var sf = new StringFormat { Alignment = StringAlignment.Center, LineAlignment = StringAlignment.Center })
                g.DrawString("A", f, Brushes.White, new RectangleF(0, -s * 0.03f, s, s), sf);
        }
        bmp.Save(path, ImageFormat.Png);
    }
}
'@

[DemoArt]::Wallpaper((Join-Path $out 'wallpaper.png'), $Width, $Height)
[DemoArt]::Cover((Join-Path $out 'cover.png'), 512)
[DemoArt]::Avatar((Join-Path $out 'avatar.png'), 192)

# Sample "recent files" (empty documents are enough for the shell to pick the right icons).
$files = Join-Path $out 'files'
Get-ChildItem $files -Force | Remove-Item -Recurse -Force
$samples = [ordered]@{
    'Project plan.docx' = 1; 'Budget 2026.xlsx' = 3; 'Launch deck.pptx' = 26; 'Meeting notes.txt' = 50
    'Cover art.png' = 75; 'Travel' = 120
}
foreach ($name in $samples.Keys) {
    $p = Join-Path $files $name
    if ($name -notmatch '\.') { New-Item -ItemType Directory $p | Out-Null }
    elseif ($name -like '*.png') { Copy-Item (Join-Path $out 'cover.png') $p }
    else { New-Item -ItemType File $p | Out-Null }
    (Get-Item $p).LastWriteTime = (Get-Date).AddHours(-$samples[$name])
}
"Demo assets written to $out"
