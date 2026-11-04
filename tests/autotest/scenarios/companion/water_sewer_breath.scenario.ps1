# Harbor's flooded sewers are the level's own place: the net from under the map leaves
# them alone (companion-water-sewer). But not for ever: told to hold in a pipe, it stays
# under water, the pipe's roof over its head, and nothing else gets it out; by the game's
# code it drowns there (energy from 60 s, then health; not seen in a pipe, only in the sea
# under the pier). Here, fixture harbor1025: told to hold in the pipe, the host on the
# deck, above the terrain and far off.
# (z 97.0: from 97.6 the body lodges in the pipe's roof, not swimming, and stays there; the
# place over the pipe is a stack of containers, the host pushed out of it any way: on top,
# to the side, or down into the pipe himself.)
# Expected before: down there to the end: FAIL. Fixed: after 40 s of it the host's game
# puts it by him.
@{
    Name = "companion-water-sewer-breath"
    Tags = @("companion", "sync", "regress")
    SummaryRu = "Компаньон застрял под водой в трубе канализации: через 40 с без воздуха его возвращает к хосту, он не тонет"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ Pipe = @(2283.0, 2871.0, 97.0); Deck = @(2385.0, 2936.0, 102.6); Within = 58 }
    Body = {
        param($P)
        Step "held in the flooded pipe, the host on the deck" {
            Send-Game host "coop_god 1"
            Pause-Game 6
            $mK = New-Mark
            Send-Game host ('#local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=2283,y=2871,z=102},300) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] others shot: "..k)')
            [void](Wait-Log host '^\[CHK\] others shot: (\d+)' 10 $mK)
            Send-Agent "fire hold" | Out-Null
            $pipe = $P.Pipe; $st = $P.Deck
            Send-Game host ('#local c=System.GetEntityByName("Companion"); g_gameRules.game:MovePlayer(g_localActorId,{x=' + $st[0] + ',y=' + $st[1] + ',z=' + $st[2] + '},{x=0,y=0,z=0}); g_gameRules.game:MovePlayer(c.id,{x=' + $pipe[0] + ',y=' + $pipe[1] + ',z=' + $pipe[2] + '},{x=0,y=0,z=0})')
            Pause-Game 1
            $script:m = New-Mark
            Send-Game companion ('#System.GetEntity(g_localActorId):SetWorldPos({x=' + $pipe[0] + ',y=' + $pipe[1] + ',z=' + $pipe[2] + '})')
            Pause-Game 1
            Send-Agent "hold" | Out-Null
        }
        Step "out of there before it drowns" {
            $out = Wait-Log companion 'out of the world' $P.Within $script:m
            Check ($null -ne $out) ("it knew: " + $(if ($out) { $out.Text -replace '^\[CoopAgent\] ', '' } else { 'no such line' }))
            $put = Wait-Log host 'Companion fell out of the world: put back' 5 $script:m
            Check ($null -ne $put) ("the host's game put it back: " + $(if ($put) { $put.Text -replace '^\[CoopAgent\] ', '' } else { 'no such line' }))
            Pause-Game 3
            $mE = New-Mark
            Send-Game host '#local c=System.GetEntityByName("Companion"); local p=c:GetWorldPos(); System.LogAlways(string.format("[CHK] the companion at %.1f %.1f %.1f, the terrain %.1f, %.1f m from the host",p.x,p.y,p.z,System.GetTerrainElevation(p),c:GetDistance(g_localActorId)))'
            $e = Wait-Log host '^\[CHK\] the companion at (-?[\d.]+) (-?[\d.]+) (-?[\d.]+), the terrain (-?[\d.]+)' 10 $mE
            Check ($e -and [double]$e.Match.Groups[3].Value -ge [double]$e.Match.Groups[4].Value - 1) ($(if ($e) { $e.Text -replace '^\[CHK\] ', '' } else { 'no line' }))
            Check ($e -and $e.Text -match ', ([0-9]|[12][0-9])\.\d m from the host$') "by the host again"
        }
        Send-Agent "fire on" | Out-Null
        Send-Agent "free" | Out-Null
    }
}
