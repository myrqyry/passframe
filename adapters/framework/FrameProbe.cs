#nullable enable
using System;
using System.Diagnostics;
using System.Runtime.InteropServices;

namespace AppBridge;

// Construct on host control thread; only draw thread calls Stamp/Publish.
// Dispose only after draw thread stops. No logging, retry, or allocations per frame.
internal sealed class FrameProbe : IDisposable
{
    private int fd;
    private ulong sequence;
    [DllImport("appbridge-sender", CallingConvention=CallingConvention.Cdecl)]
    private static extern int appbridge_frame_open();
    [DllImport("appbridge-sender", CallingConvention=CallingConvention.Cdecl)]
    private static extern int appbridge_frame_send(int fd, ulong sequence, ulong draw, ulong swap, ulong done);
    [DllImport("appbridge-sender", CallingConvention=CallingConvention.Cdecl)]
    private static extern void appbridge_pcm_close(int fd);

    private FrameProbe(int fd) => this.fd=fd;
    public static FrameProbe? TryOpen()
    {
        if (!OperatingSystem.IsLinux() || Environment.GetEnvironmentVariable("APPBRIDGE_FRAME_TIMING")!="1") return null;
        int fd=-1;
        try
        {
            fd=appbridge_frame_open();
            if(fd<0) return null;
            appbridge_frame_send(fd,0,0,0,0); // resolve before entering draw thread
            return new FrameProbe(fd);
        }
        catch(Exception e) when(e is DllNotFoundException || e is EntryPointNotFoundException || e is BadImageFormatException)
        {
            if(fd>=0) try { appbridge_pcm_close(fd); } catch(EntryPointNotFoundException) {}
            return null;
        }
    }
    public ulong Stamp()
    {
        ulong t=(ulong)Stopwatch.GetTimestamp(), f=(ulong)Stopwatch.Frequency;
        return t/f*1000000000UL+t%f*1000000000UL/f;
    }
    public void Publish(ulong draw,ulong swap)
    {
        appbridge_frame_send(fd,++sequence,draw,swap,Stamp());
    }
    public void Dispose()
    {
        if(fd>=0){appbridge_pcm_close(fd);fd=-1;}
    }
}
