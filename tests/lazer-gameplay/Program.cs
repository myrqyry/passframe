using osu.Framework;
using osu.Framework.Platform;
using osu.Game;
using osu.Game.Database;
using osu.Game.Scoring;
using osu.Game.Screens;
using osu.Game.Screens.Play;
using System.Diagnostics;
using osu.Framework.Graphics;
using osu.Framework.Graphics.Containers;
using osu.Framework.Graphics.Shapes;
using osu.Framework.Graphics.Rendering;
using osu.Framework.Graphics.Sprites;
using osuTK;
using osuTK.Graphics;
using osu.Game.Overlays.Notifications;

// Standalone offline diagnostic using the client's own public replay API.
// Never patches the installed client or simulates gameplay input.
sealed class ProbeGame(string map, string replay) : OsuGame
{
    public override Version AssemblyVersion => new(2026, 1005, 0, 0);
    private bool started, observed;
    private int judgements;
    private VisualMarker? marker;
    private static ulong nowNs()
    {
        ulong t=(ulong)Stopwatch.GetTimestamp(), f=(ulong)Stopwatch.Frequency;
        return t/f*1000000000UL+t%f*1000000000UL/f;
    }
    private void observe()
    {
        if(observed || ScreenStack?.CurrentScreen is not ReplayPlayer player || !player.LoadedBeatmapSuccessfully) return;
        observed=true;
        Console.WriteLine($"PROBE_MODE {player.GameplayState.Ruleset.RulesetInfo.OnlineID}");
        Console.WriteLine($"PROBE_PLAYER_ENTER {nowNs()}");
        player.GameplayState.ScoreProcessor.NewJudgement += result =>
        {
            Console.WriteLine(FormattableString.Invariant($"PROBE_JUDGEMENT {++judgements} {result.HitObject.StartTime} {result.TimeAbsolute} {result.Type} {(result.IsHit?1:0)} {nowNs()}"));
            marker?.SetId(judgements);
        };
        player.OnShowingResults += () => Console.WriteLine($"PROBE_PLAYER_RESULTS {(player.GameplayState.HasPassed?1:0)} {(player.GameplayState.HasFailed?1:0)} {nowNs()}");
    }
    protected override void LoadComplete()
    {
        base.LoadComplete();
        if(Environment.GetEnvironmentVariable("APPBRIDGE_TEST_VISUAL_TRACE")=="1"){
            marker=new VisualMarker {RelativeSizeAxes=Axes.Both,Depth=float.MinValue};
            Add(marker);
        }
        Scheduler.AddDelayed(tryStart, 250, true);
        Scheduler.AddDelayed(observe, 10, true);
    }
    private void tryStart()
    {
        if (started || ScreenStack?.CurrentScreen?.GetType().Name != "MainMenu") return;
        started = true;
        _ = importAndPlay();
    }
    private async Task importAndPlay()
    {
        try
        {
            var maps = (await BeatmapManager.Import(new ProgressNotification(), [new ImportTask(new MemoryStream(File.ReadAllBytes(map)), Path.GetFileName(map))])).ToArray();
            if (maps.Length != 1) throw new InvalidOperationException("Expected one fixture map");
            Console.WriteLine("PROBE_MAP_IMPORTED");
            var scores = (await ScoreManager.Import(new ProgressNotification(), [new ImportTask(new MemoryStream(File.ReadAllBytes(replay)), Path.GetFileName(replay))])).ToArray();
            if (scores.Length != 1) throw new InvalidOperationException("Expected one fixture replay");
            Console.WriteLine("PROBE_REPLAY_IMPORTED");
            Schedule(() => scores[0].PerformRead(score => PresentScore(score, ScorePresentType.Gameplay)));
        }
        catch (Exception e)
        {
            Console.Error.WriteLine("PROBE_FAILED " + e);
            // The bounded isolated runner terminates the failed diagnostic.
        }
    }
}
// Original diagnostic overlay: immutable identity in the draw node, not game input.
sealed class VisualMarker : Container
{
    private readonly Box[] cells=new Box[16];
    private readonly DrawStamp stamp=new();
    public VisualMarker(){
        for(int i=0;i<16;i++){
            var cell=i==15?stamp:new Box();
            cell.RelativePositionAxes=Axes.Both;cell.RelativeSizeAxes=Axes.Both;
            cell.Position=new Vector2(.02f+.03f*i,.025f);cell.Size=new Vector2(.03f,.065f);
            cell.Colour=Color4.Black;cells[i]=cell;AddInternal(cell);
        }
        Alpha=0;
    }
    public void SetId(int id){
        if(id<1||id>64)return;
        Alpha=1;
        cells[0].Colour=Color4.Magenta;cells[15].Colour=Color4.Cyan;
        for(int i=0;i<7;i++){
            bool bit=(id&(1<<i))!=0;
            cells[1+i].Colour=bit?Color4.White:Color4.Black;
            cells[8+i].Colour=bit?Color4.Black:Color4.White;
        }
        stamp.Id=id;stamp.Invalidate(Invalidation.DrawNode);
        Scheduler.AddDelayed(()=>{if(stamp.Id==id)Alpha=0;},100);
    }
    private sealed class DrawStamp:Box{
        public int Id;
        private int last;
        protected override DrawNode CreateDrawNode()=>new StampNode(this);
        private sealed class StampNode(DrawStamp source):SpriteDrawNode(source){
            private int id;
            public override void ApplyState(){base.ApplyState();id=source.Id;}
            protected override void Draw(IRenderer renderer){
                base.Draw(renderer);
                if(id>0 && id>source.last){
                    source.last=id;
                    ulong t=(ulong)Stopwatch.GetTimestamp(),f=(ulong)Stopwatch.Frequency;
                    ulong ns=t/f*1000000000UL+t%f*1000000000UL/f;
                    Console.WriteLine($"PROBE_VISUAL_DRAW {id} {ns}");
                }
            }
        }
    }
}
static class Program
{
    [STAThread]
    static void Main(string[] args)
    {
        if (args.Length != 2 || Environment.GetEnvironmentVariable("APPBRIDGE_OFFLINE_GAMEPLAY") != "1")
            throw new InvalidOperationException("Only run using the isolated AppBridge fixture runner");
        using var host = Host.GetSuitableDesktopHost("osu", new HostOptions { FriendlyGameName = "AppBridge offline replay diagnostic" });
        host.Run(new ProbeGame(Path.GetFullPath(args[0]), Path.GetFullPath(args[1])));
    }
}
