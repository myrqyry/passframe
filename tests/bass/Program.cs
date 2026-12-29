using System;
using System.Threading;
using System.IO;
using System.Net.Sockets;
using ManagedBass;
using ManagedBass.Mix;
using AppBridge;

static class Program
{
    static void Check(bool v,string why) { if(!v) throw new Exception(why+": "+Bass.LastError); }
    static unsafe int Main(string[] args)
    {
        Check(Bass.Init(0,44100),"Init BASS no-sound");
        try
        {
            if(args.Length==3 && args[0]=="--stream") StreamBoth(args[1],args[2]);
            else { TestCaptureTimeline(); Run("music",0.25f,false); Run("hits",0.5f,true); TestLifecycle(); }
        }
        finally { Bass.Free(); }
        return 0;
    }
    static void TestCaptureTimeline()
    {
        foreach(int rate in new[]{44100,48000})
        {
            var timeline=new CaptureTimeline();
            ulong start=1000000000, now=start, last=0;
            int n=rate/100, dropped=0;
            void block(ulong t)
            {
                if(!timeline.TryStamp(t,n,rate,out ulong first)){dropped++;return;}
                Check(first>last,"clock order");
                Check(first+(ulong)n*1000000000/(uint)rate<=t+80000000,"bounded entire callback");
                last=first;
            }
            for(int i=0;i<20;i++)block(start+(ulong)i*10000000);
            Check(dropped==0,"normal pacing");
            now=start+300000000;
            // Callback burst after a scheduler stall. Never leave a partial block
            // beyond the receiver's future window, even if generation runs ahead.
            for(int i=0;i<12;i++)block(now+(ulong)i*1000);
            Check(dropped>0,"overrun bounded");
            int old=dropped;
            for(int i=1;i<=200;i++)block(now+(ulong)i*10000000);
            Check(dropped==old,"steady pacing recovers without repeated drops");
            Check(timeline.DroppedFrames==(long)dropped*n,"explicit skipped sample count");
        }
        Console.WriteLine("bounded BASS capture timestamp recovery passed");
    }
    static void TestLifecycle()
    {
        Check(MixerTapController.FindBus("TrackMixer","TrackMixer=music;SampleMixer=effects")=="music","explicit track mapping");
        Check(MixerTapController.FindBus("Other","TrackMixer=music;SampleMixer=effects")==null,"unmapped mixer disabled");
        Check(MixerTapController.FindBus("TrackMixer","TrackMixer=a;TrackMixer=b")==null,"duplicate mixer mapping rejected");
        Check(MixerTapController.FindBus("TrackMixer","TrackMixer=a;SampleMixer=a")==null,"duplicate bus rejected");
        Check(MixerTapController.FindBus("TrackMixer","TrackMixer=../bad")==null,"invalid bus rejected");
        const string bus="lifecycle";
        string path=Path.Combine(Environment.GetEnvironmentVariable("XDG_RUNTIME_DIR")!, "appbridge-"+bus+".sock");
        using var lifecycle = new MixerTapController("TrackMixer","TrackMixer="+bus,_=>{});
        int mixer=BassMix.CreateMixerStream(44100,2,BassFlags.Decode|BassFlags.MixerNonStop);
        Check(mixer!=0,"create lifecycle mixer");
        lifecycle.Tick(mixer);
        Check(!lifecycle.Attached,"missing receiver does not attach");
        using var receiver=new Socket(AddressFamily.Unix,SocketType.Dgram,ProtocolType.Unspecified);
        receiver.Bind(new UnixDomainSocketEndPoint(path));receiver.ReceiveTimeout=1000;
        Thread.Sleep(1100);
        lifecycle.Tick(mixer);
        Check(lifecycle.Attached,"late receiver attached");
        byte[] pcm=new byte[256*4],packet=new byte[4096];
        Check(Bass.ChannelGetData(mixer,pcm,pcm.Length)==pcm.Length,"render attached mixer");
        Check(receiver.Receive(packet)==16+256*8,"first lifecycle packet");
        using(var duplicate=new MixerTapController("TrackMixer","TrackMixer="+bus,_=>{}))
        {
            duplicate.Tick(mixer);
            Check(!duplicate.Attached,"duplicate producer prevented");
        }
        receiver.Close();File.Delete(path);
        for(int i=0;i<20;i++){ Check(Bass.ChannelGetData(mixer,pcm,pcm.Length)==pcm.Length,"render during disconnect"); Thread.Sleep(6); }
        using var restarted=new Socket(AddressFamily.Unix,SocketType.Dgram,ProtocolType.Unspecified);
        restarted.Bind(new UnixDomainSocketEndPoint(path));restarted.ReceiveTimeout=1000;
        Thread.Sleep(1100);
        lifecycle.Tick(mixer);
        Check(lifecycle.Attached,"receiver restarted");
        Check(Bass.ChannelGetData(mixer,pcm,pcm.Length)==pcm.Length,"render after receiver restart");
        Check(restarted.Receive(packet)==16+256*8,"packet after receiver restart");
        lifecycle.BeforeMixerFree();
        Check(Bass.StreamFree(mixer),"free lifecycle mixer");
        lifecycle.AfterMixerFree();
        mixer=BassMix.CreateMixerStream(44100,2,BassFlags.Decode|BassFlags.MixerNonStop);
        Check(mixer!=0,"recreate lifecycle mixer");
        lifecycle.Tick(mixer);
        Check(lifecycle.Attached,"recreated mixer attached");
        Check(Bass.ChannelGetData(mixer,pcm,pcm.Length)==pcm.Length,"render recreated mixer");
        Check(restarted.Receive(packet)==16+256*8,"packet after mixer recreation");
        lifecycle.BeforeMixerFree();Check(Bass.StreamFree(mixer),"free recreated mixer");lifecycle.AfterMixerFree();
        restarted.Close();File.Delete(path);
        Console.WriteLine("mixer lifecycle and explicit mapping passed");
    }
    static unsafe void StreamBoth(string musicBus,string hitsBus)
    {
        // Real decode mixers, driven at realtime pace, no playback device.
        StreamProcedure music=(h,p,n,u)=>{for(int i=0;i<n/2;i++) ((short*)p)[i]=8192; return n;};
        StreamProcedure hits=(h,p,n,u)=>{for(int i=0;i<n/4;i++) ((float*)p)[i]=0.5f; return n;};
        int ms=Bass.CreateStream(44100,2,BassFlags.Decode,music,IntPtr.Zero);
        int hs=Bass.CreateStream(44100,2,BassFlags.Decode|BassFlags.Float,hits,IntPtr.Zero);
        int mm=BassMix.CreateMixerStream(44100,2,BassFlags.Decode);
        int hm=BassMix.CreateMixerStream(44100,2,BassFlags.Decode|BassFlags.Float);
        Check(ms!=0 && hs!=0 && mm!=0 && hm!=0,"create two mixers");
        Check(BassMix.MixerAddChannel(mm,ms,BassFlags.MixerChanNoRampin),"music mix");
        Check(BassMix.MixerAddChannel(hm,hs,BassFlags.MixerChanNoRampin),"hits mix");
        byte[] m=new byte[441*4],h=new byte[441*8];
        using(var mt=new BassTap(mm,musicBus))
        using(var ht=new BassTap(hm,hitsBus))
        {
            var watch=System.Diagnostics.Stopwatch.StartNew();
            for(int i=0;i<300;i++)
            {
                Check(Bass.ChannelGetData(mm,m,m.Length)==m.Length,"music render");
                Check(Bass.ChannelGetData(hm,h,h.Length)==h.Length,"hits render");
                int wait=(i+1)*10-(int)watch.ElapsedMilliseconds;
                if(wait>0) Thread.Sleep(wait);
            }
        }
        Bass.StreamFree(mm);Bass.StreamFree(hm);Bass.StreamFree(ms);Bass.StreamFree(hs);
        GC.KeepAlive(music);GC.KeepAlive(hits);
    }
    static unsafe void Run(string bus,float value,bool floating)
    {
        var flags=BassFlags.Decode | (floating?BassFlags.Float:BassFlags.Default);
        StreamProcedure generate=(handle,ptr,len,user)=>{
            if(floating) for(int i=0;i<len/4;i++) ((float*)ptr)[i]=value;
            else for(int i=0;i<len/2;i++) ((short*)ptr)[i]=(short)(value*32768);
            return len;
        };
        int src=Bass.CreateStream(44100,2,flags,generate,IntPtr.Zero);
        int mixer=BassMix.CreateMixerStream(44100,2,flags);
        Check(src!=0 && mixer!=0,"create real streams");
        Check(BassMix.MixerAddChannel(mixer,src,BassFlags.MixerChanNoRampin),"add source");
        byte[] output=new byte[512*(floating?8:4)];
        Check(Bass.ChannelGetData(mixer,output,output.Length)==output.Length,"baseline render");
        for(int i=0;i<8;i++) Check(Bass.ChannelGetData(mixer,output,output.Length)==output.Length,"warm render");
        byte[] baseline=(byte[])output.Clone();
        Check(!BassTap.TryAttach(mixer,"missing-bus",out var absent,out var reason) && absent==null && !string.IsNullOrEmpty(reason),"missing receiver must fail open");
        Check(Bass.ChannelGetData(mixer,output,output.Length)==output.Length && output.AsSpan().SequenceEqual(baseline),"untapped render stability");
        using(var tap=new BassTap(mixer,bus))
        {
            Check(Bass.ChannelGetData(mixer,output,output.Length)==output.Length,"render with tap");
            if(!output.AsSpan().SequenceEqual(baseline)) Console.WriteLine($"baseline {Convert.ToHexString(baseline.AsSpan(0,16))} got {Convert.ToHexString(output.AsSpan(0,16))}");
            Check(output.AsSpan().SequenceEqual(baseline),"DSP changed original audio");
            Thread.Sleep(20);
            Check(Bass.ChannelGetData(mixer,output,output.Length)==output.Length,"second render");
        }
        Check(Bass.StreamFree(mixer),"free mixer");
        Check(Bass.StreamFree(src),"free source");
        GC.KeepAlive(generate);
        Console.WriteLine(bus+" original render unchanged");
    }
}
