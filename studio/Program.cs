using System;
using System.Windows;

namespace Sophie2DualSenseStudio;

public static class Program
{
    [STAThread]
    public static void Main()
    {
        var app = new Application();
        app.Run(new StudioWindow());
    }
}
