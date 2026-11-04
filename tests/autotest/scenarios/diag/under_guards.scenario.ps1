# The put-back must leave the level's own places under its terrain alone: it stops for a vis area,
# a hole in the terrain, a floor right below. No regression run crossed from above the terrain to
# under it, so those guards have never been seen stopping anything. Here a push is made by hand: the
# companion just above the terrain's line (its centre over it) and one short step on under it, at
# the pier (nothing below: put back, the control) and in Harbor's sewer pipes (a vis area; past the
# last one with a floor below: left alone).
@{
    Name = "companion-under-guards"
    Tags = @("diag")
    SummaryRu = "Диагностика: возврат на поверхность срабатывает на причале и не трогает канализацию под рельефом"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{
        Spots = @(
            @{ Name = "the pier (control)"; X = 2389.0; Y = 2945.0; Below = 1.25; Want = $true },
            @{ Name = "the sewer pipe, a vis area"; X = 2283.0; Y = 2874.0; Below = 3.3; Want = $false },
            @{ Name = "the far end of the sewer, a floor below"; X = 2197.0; Y = 2905.0; Below = 3.3; Want = $false }
        )
        Tries = 6
    }
    Body = {
        param($P)
        Step "nobody else there" {
            Send-Game host "coop_god 1"
            Pause-Game 6
            foreach ($c in @(@(2388, 2944), @(2283, 2871), @(2197, 2902))) {
                $mK = New-Mark
                Send-Game host ('#local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=' + $c[0] + ',y=' + $c[1] + ',z=102},300) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] others shot: "..k)')
                [void](Wait-Log host '^\[CHK\] others shot: (\d+)' 10 $mK)
            }
            Send-Agent "fire hold" | Out-Null
            Send-Game companion "coop_agent_fps 20"
            # (the second step 0.1 s after the first: a frame of its game above the line, 80 ms at
            # worst, and it has not fallen under the line by itself yet, in the earth over the pipe)
            Send-Game companion '#function AtPush(x,y,below) local e=System.GetEntity(g_localActorId); local g=System.GetTerrainElevation({x=x,y=y,z=0}); e:SetWorldPos({x=x,y=y,z=g-1.0}); Script.SetTimer(100,function() local p=e:GetWorldPos(); local z0=p.z; e:SetWorldPos({x=x,y=y,z=g-below}); local q=e:GetWorldPos(); System.LogAlways(string.format("[CHK] pushed by hand at %.1f %.1f from z %.2f to z %.2f, the terrain %.2f",x,y,z0,q.z,g)) end) end'
        }
        Step "the push by hand" {
            foreach ($s in $P.Spots) {
                $yes = 0; $real = 0
                for ($i = 1; $i -le $P.Tries; $i++) {
                    Send-Game host ('#local c=System.GetEntityByName("Companion"); g_gameRules.game:MovePlayer(c.id,{x=' + $s.X + ',y=' + $s.Y + ',z=System.GetTerrainElevation({x=' + $s.X + ',y=' + $s.Y + ',z=0})+0.3},{x=0,y=0,z=0})')
                    Send-Game companion ('#local e=System.GetEntity(g_localActorId); e:SetWorldPos({x=' + $s.X + ',y=' + $s.Y + ',z=System.GetTerrainElevation({x=' + $s.X + ',y=' + $s.Y + ',z=0})+0.3}); e:AwakePhysics(1)')
                    Send-Agent "hold" | Out-Null
                    Pause-Game 2
                    $mA = New-Mark
                    Send-Game companion ('#AtPush(' + $s.X + ',' + $s.Y + ',' + $s.Below + ')')
                    $d = Wait-Log companion '^\[CHK\] pushed by hand at .* from z (-?[\d.]+) to z (-?[\d.]+), the terrain (-?[\d.]+)' 5 $mA
                    Pause-Game 1
                    $pushed = Count-Log companion 'pushed under the terrain' $mA
                    if ($pushed -gt 0) { $yes++ }
                    $valid = $d -and ([double]$d.Match.Groups[1].Value + 1.2 -ge [double]$d.Match.Groups[3].Value) -and ([double]$d.Match.Groups[2].Value + 1.2 -lt [double]$d.Match.Groups[3].Value) -and ([double]$d.Match.Groups[1].Value - [double]$d.Match.Groups[2].Value -lt 2.5)
                    Check $true ("{0} try {1}: {2}; {3}; put back {4}" -f $s.Name, $i, $(if ($d) { $d.Text -replace '^\[CHK\] ', '' } else { 'no line' }), $(if ($valid) { "a real crossing" } else { "NOT a crossing" }), $pushed)
                    if ($valid) { $real++ }
                }
                Require ($real -ge 3) "$($s.Name): real crossings: $real of $($P.Tries)"
                if ($s.Want) { Check ($yes -ge 3) ("{0}: put back in {1} of {2}" -f $s.Name, $yes, $P.Tries) }
                else { Check ($yes -eq 0) ("{0}: left alone, put back in {1} of {2}" -f $s.Name, $yes, $P.Tries) }
            }
        }
        Send-Agent "fire on" | Out-Null
    }
}
