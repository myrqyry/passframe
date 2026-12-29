#nullable enable
using System;
using System.Collections.Generic;
using System.Diagnostics;
using ManagedBass;

namespace AppBridge;

// One controller per framework mixer, called exclusively on its audio control thread.
// No locks, discovery, logging or reconnection from the native DSP callback.
public sealed class MixerTapController : IDisposable
{
    private static readonly HashSet<string> claimed = new();
    private readonly string? bus;
    private readonly Action<string> log;
    private BassTap? tap;
    private long retryAt;
    private bool detachFailed;
    private bool claimedBus;
    private long reportedLeadDrops;
    public bool Attached => tap!=null && !detachFailed;

    public MixerTapController(string identifier,string? mapping,Action<string> log)
    {
        this.log=log;
        bus=FindBus(identifier,mapping);
        if(!string.IsNullOrEmpty(mapping)) log($"[AppBridge] mixer {identifier} => {bus??"(not selected)"}");
    }
    public static string? FindBus(string identifier,string? mapping)
    {
        if(string.IsNullOrEmpty(mapping)) return null;
        var names=new Dictionary<string,string>(StringComparer.Ordinal);
        var buses=new HashSet<string>(StringComparer.Ordinal);
        foreach(var entry in mapping.Split(';',StringSplitOptions.RemoveEmptyEntries))
        {
            var pair=entry.Split('=');
            if(pair.Length!=2 || string.IsNullOrEmpty(pair[0]) || pair[1].Length is <1 or >32) return null;
            foreach(char c in pair[1])
                if(!(c is >= 'A' and <= 'Z' or >= 'a' and <= 'z' or >= '0' and <= '9' or '-' or '_')) return null;
            if(!names.TryAdd(pair[0],pair[1]) || !buses.Add(pair[1])) return null;
        }
        return names.TryGetValue(identifier,out var result)?result:null;
    }
    public void Tick(int mixer)
    {
        if(bus==null || mixer==0 || detachFailed) return;
        long now=Stopwatch.GetTimestamp();
        if(now<retryAt) return;
        retryAt=now+Stopwatch.Frequency;
        if(tap!=null)
        {
            long dropped=tap.CaptureLeadDroppedFrames;
            if(dropped!=reportedLeadDrops){
                log($"[AppBridge] capture lead budget bus={bus} dropped_frames={dropped}");
                reportedLeadDrops=dropped;
            }
            if(!tap.TransportUnavailable) return;
            BeforeMixerFree();
            if(detachFailed) return;
        }
        // Distinct instances with identical identifiers must never interleave PCM.
        lock(claimed) { if(!claimed.Add(bus)) return; claimedBus=true; }
        if(BassTap.TryAttach(mixer,bus,out tap,out _)) {reportedLeadDrops=0;log($"[AppBridge] attached {bus}");}
        else ReleaseClaim();
    }
    private void ReleaseClaim()
    {
        if(!claimedBus) return;
        lock(claimed) claimed.Remove(bus!);
        claimedBus=false;
    }
    public void BeforeMixerFree()
    {
        retryAt=0;
        if(tap==null) {ReleaseClaim();return;}
        if(!tap.TryDetach()) {detachFailed=true;log($"[AppBridge] detach deferred until mixer free: {bus}");return;}
        tap=null;
        detachFailed=false;
        ReleaseClaim();
    }
    public void AfterMixerFree()
    {
        tap?.ReleaseAfterMixerFreed();
        tap=null;detachFailed=false;retryAt=0;ReleaseClaim();
    }
    public void Dispose() => BeforeMixerFree();
}
