# As companion-water-sewer, the far end of the sewer: past the last vis area (portal 103,
# the map's data), the terrain still over it; the net would put it by the host again and
# again, the host down there too (the review).
# The out-of-the-world net (companion-under-pier) must leave the level's own places
# under its terrain alone. Harbor's sewers lie 5 m under the terrain, flooded (a water
# volume at z 100, the pipes z 96.5-99.4): swimming there counted as "in the water
# under the terrain", and the companion was put back by the host every 2 s for as long
# as he was down there (the review). Here, fixture harbor1025: both in a sewer pipe.
# Expected before: "out of the world": FAIL. Fixed: nothing of the sort.
@{
    Name = "companion-water-sewer-end"
    Tags = @("companion", "sync", "regress")
    SummaryRu = "Конец затопленной канализации Штурма: компаньон с хостом не считает себя провалившимся под карту"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ Pipe = @(2197.0, 2902.0, 97.6); Watch = 15 }
    Body = {
        param($P)
        Step "both in the flooded pipe" {
            Send-Game host "coop_god 1"
            Pause-Game 6
            $mK = New-Mark
            Send-Game host ('#local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=2197,y=2902,z=102},300) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] others shot: "..k)')
            [void](Wait-Log host '^\[CHK\] others shot: (\d+)' 10 $mK)
            Send-Agent "fire hold" | Out-Null
            $p = $P.Pipe
            Send-Game host ('#local c=System.GetEntityByName("Companion"); g_gameRules.game:MovePlayer(g_localActorId,{x=' + $p[0] + ',y=' + $p[1] + ',z=' + $p[2] + '},{x=0,y=0,z=0}); g_gameRules.game:MovePlayer(c.id,{x=' + $p[0] + ',y=' + ($p[1] + 3) + ',z=' + $p[2] + '},{x=0,y=0,z=0})')
            Pause-Game 1
            $script:m = New-Mark
            Send-Game companion ('#System.GetEntity(g_localActorId):SetWorldPos({x=' + $p[0] + ',y=' + ($p[1] + 3) + ',z=' + $p[2] + '})')
        }
        Step "it stays down there with him" {
            Pause-Game $P.Watch
            $mE = New-Mark
            Send-Game host '#local c=System.GetEntityByName("Companion"); local p=c:GetWorldPos(); System.LogAlways(string.format("[CHK] the companion at %.1f %.1f %.1f, the terrain %.1f, %.1f m from the host",p.x,p.y,p.z,System.GetTerrainElevation(p),c:GetDistance(g_localActorId)))'
            $e = Wait-Log host '^\[CHK\] the companion at (-?[\d.]+) (-?[\d.]+) (-?[\d.]+), the terrain (-?[\d.]+)' 10 $mE
            Check $true ($(if ($e) { $e.Text -replace '^\[CHK\] ', '' } else { 'no line' }))
            Require ($e -and [double]$e.Match.Groups[3].Value -lt [double]$e.Match.Groups[4].Value - 1) "under the terrain: the net is put to the test"
            Check ((Count-Log companion 'out of the world' $script:m) -eq 0) "no 'out of the world'"
            Check ((Count-Log host 'fell out of the world' $script:m) -eq 0) "not put back"
        }
        Send-Agent "fire on" | Out-Null
    }
}
