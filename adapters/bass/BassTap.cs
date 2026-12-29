#nullable enable
using System;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Threading;
using ManagedBass;

namespace AppBridge;

// Cooperative adapter: caller owns the mixer and its control thread.
// Attach/detach on that thread, and dispose before freeing/recreating the mixer.
// No library replacement, channel reads, playback mutations, or global BASS config.
// Single callback owner. Keep estimated sample time continuous through ordinary
// callback jitter. If generation gets too far ahead, discard a whole callback
// rather than emitting a partly accepted block or rewinding an accepted clock.
// This is a bounded capture policy, not a hardware clock or resampler.
internal sealed class CaptureTimeline
{
    private ulong next;
    private long droppedFrames;
    public long DroppedFrames => Interlocked.Read(ref droppedFrames);
    public bool TryStamp(ulong now,int frames,int rate,out ulong first)
    {
        first=next==0 || (now>next && now-next>40000000UL)?now:next;
        ulong duration=(ulong)frames*1000000000UL/(uint)rate;
        // End-of-block budget leaves 20 ms headroom below the receiver's
        // 100 ms future-start guard. No partial timestamp rollover.
        if(duration>80000000UL || (first>now && first-now>80000000UL-duration))
        {
            Interlocked.Add(ref droppedFrames,frames);
            return false;
        }
        next=first+duration;
        return true;
    }
}
public sealed unsafe class BassTap : IDisposable
{
    private readonly int channel, fd, rate;
    private readonly bool floating, trace;
    private readonly DSPProcedure callback;
    private int dsp;
    private int failures, disabled;
    public bool TransportUnavailable => Volatile.Read(ref failures)>=16;
    private readonly CaptureTimeline timeline=new();
    public long CaptureLeadDroppedFrames => timeline.DroppedFrames;
    [DllImport("appbridge-sender", CallingConvention=CallingConvention.Cdecl)]
    private static extern int appbridge_pcm_open([MarshalAs(UnmanagedType.LPUTF8Str)] string bus);
    [DllImport("appbridge-sender", CallingConvention=CallingConvention.Cdecl)]
    private static extern void appbridge_pcm_close(int fd);
    [DllImport("appbridge-sender", CallingConvention=CallingConvention.Cdecl)]
    private static extern int appbridge_pcm_send_rate(int fd, float* data, uint frames, ulong ns, uint hz);
    [DllImport("appbridge-sender", CallingConvention=CallingConvention.Cdecl)]
    private static extern int appbridge_pcm_send_rate_traced(int fd, float* data, uint frames, ulong ns, uint hz, ulong callbackNs);
    // Optional capture must not prevent the game from creating a mixer.
    public static bool TryAttach(int mixer, string bus, out BassTap? tap, out string? error)
    {
        try { tap=new BassTap(mixer,bus);error=null;return true; }
        catch(Exception e) when(e is InvalidOperationException || e is NotSupportedException ||
                                e is DllNotFoundException || e is EntryPointNotFoundException ||
                                e is BadImageFormatException || e is BassException)
        { tap=null;error=e.Message;return false; }
    }
    public BassTap(int mixer, string bus)
    {
        var info=Bass.ChannelGetInfo(mixer);
        if(info.Channels!=2 || (info.Frequency!=44100 && info.Frequency!=48000) ||
           (!Bass.FloatingPointDSP && (info.Flags & BassFlags.Byte)!=0))
            throw new NotSupportedException("AppBridge requires stereo float or signed 16-bit PCM at 44.1/48 kHz.");
        channel=mixer;
        rate=info.Frequency;
        floating=Bass.FloatingPointDSP || (info.Flags & BassFlags.Float)!=0;
        trace=Environment.GetEnvironmentVariable("APPBRIDGE_TEST_AUDIO_TRACE")=="1";
        callback=OnData;
        fd=appbridge_pcm_open(bus);
        if(fd<0) throw new InvalidOperationException("AppBridge receiver bus is unavailable.");
        try
        {
            // Resolve the native send entry point before entering the DSP callback.
            appbridge_pcm_send_rate(fd,null,0,0,(uint)rate);
            if(trace) appbridge_pcm_send_rate_traced(fd,null,0,0,(uint)rate,0);
            dsp=Bass.ChannelSetDSP(channel,callback,IntPtr.Zero,-1000);
            if(dsp==0) throw new InvalidOperationException($"BASS DSP attach failed: {Bass.LastError}");
        }
        catch { appbridge_pcm_close(fd);throw; }
    }
    private static ulong NowNs()
    {
        ulong t=(ulong)Stopwatch.GetTimestamp(), f=(ulong)Stopwatch.Frequency;
        return t/f*1000000000UL+t%f*1000000000UL/f;
    }
    private void OnData(int handle,int mixer,IntPtr buffer,int length,IntPtr user)
    {
        if(Volatile.Read(ref disabled)!=0) return;
        int stride=floating?8:4;
        if(buffer==IntPtr.Zero || length<=0 || length%stride!=0) return;
        int frames=length/stride;
        // Capture-generation timestamp, not device presentation. Limit accepted
        // block duration to avoid misrepresenting offline/burst decode as realtime.
        if(frames>rate/10) return;
        ulong now=NowNs();
        if(!timeline.TryStamp(now,frames,rate,out ulong first))return;
        float* converted=stackalloc float[512];
        for(int off=0;off<frames;off+=256)
        {
            int n=Math.Min(256,frames-off);
            float* data;
            if(floating) data=(float*)buffer+off*2;
            else
            {
                short* input=(short*)buffer+off*2;
                for(int i=0;i<n*2;i++) converted[i]=input[i]/32768f;
                data=converted;
            }
            ulong timestamp=first+(ulong)off*1000000000UL/(uint)rate;
            int result=trace?appbridge_pcm_send_rate_traced(fd,data,(uint)n,timestamp,(uint)rate,now):
                appbridge_pcm_send_rate(fd,data,(uint)n,timestamp,(uint)rate);
            if(result!=0) Volatile.Write(ref failures,0);
            else if(Volatile.Read(ref failures)<16) Interlocked.Increment(ref failures);
        }

    }
    // Control thread only. If removal fails, disable callback but retain the
    // descriptor until the owner confirms BASS has actually freed the mixer.
    public bool TryDetach()
    {
        Volatile.Write(ref disabled,1);
        if(dsp==0) return true;
        if(!Bass.ChannelRemoveDSP(channel,dsp)) return false;
        ReleaseAfterMixerFreed();
        return true;
    }
    public void ReleaseAfterMixerFreed()
    {
        if(dsp==0) return;
        dsp=0;
        appbridge_pcm_close(fd);
        GC.KeepAlive(callback);
    }
    public void Dispose()
    {
        if(!TryDetach())
            throw new InvalidOperationException($"Detach before freeing the mixer: {Bass.LastError}");
    }
}
