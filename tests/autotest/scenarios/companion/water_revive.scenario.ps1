# The companion now comes up to the surface whenever its head is under water
# (companion-water-surface): the one dive it has a reason for is down to a downed
# teammate lying deep. Here, fixture harbor1025: the host goes down 8 m under the
# water beside the quay, the companion 15 m off on the deck. Without this rule it
# stayed at the surface "reviving" for good, the host down until a checkpoint.
@{
    Name = "companion-water-revive"
    Tags = @("companion", "revive", "regress")
    SummaryRu = "Хост упал глубоко под воду: компаньон ныряет к нему и поднимает его"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ Deck = @(2385.0, 2936.0, 102.6); Body = @(2372.0, 2942.0, 92.0); Within = 60 }
    Body = {
        param($P)
        Step "the host down deep under the water" {
            Send-Game host "coop_god 1"
            Pause-Game 6
            $mK = New-Mark
            Send-Game host ('#local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=2388,y=2944,z=102},300) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] others shot: "..k)')
            [void](Wait-Log host '^\[CHK\] others shot: (\d+)' 10 $mK)
            Send-Agent "fire hold" | Out-Null
            $d = $P.Deck; $b = $P.Body
            Send-Game host ('#local c=System.GetEntityByName("Companion"); g_gameRules.game:MovePlayer(c.id,{x=' + $d[0] + ',y=' + $d[1] + ',z=' + $d[2] + '},{x=0,y=0,z=0}); g_gameRules.game:MovePlayer(g_localActorId,{x=' + $b[0] + ',y=' + $b[1] + ',z=' + $b[2] + '},{x=0,y=0,z=0})')
            Pause-Game 1.5
            $script:m = New-Mark
            Send-Game host "coop_god 0", "coop_test_kill Nomad"
            Pause-Game 1
            Send-Game host "coop_god 1"
        }
        Step "it dives and revives him" {
            $up = Wait-Log host 'revived Nomad|Nomad is up again' $P.Within $script:m
            $mE = New-Mark
            Send-Game host '#local c=System.GetEntityByName("Companion"); local n=System.GetEntityByName("Nomad"); local p=c:GetWorldPos(); local q=n:GetWorldPos(); System.LogAlways(string.format("[CHK] the companion at z %.1f, the host at z %.1f, %.1f m apart",p.z,q.z,math.sqrt((p.x-q.x)^2+(p.y-q.y)^2)))'
            $e = Wait-Log host '^\[CHK\] the companion at z' 10 $mE
            Check $true ($(if ($e) { $e.Text -replace '^\[CHK\] ', '' } else { 'no line' }))
            Check ($null -ne $up) "it revived him under the water within $($P.Within) s"
            Check ((Count-Log host 'DAMAGE player Companion by Companion' $script:m) -eq 0) "it did not drown"
        }
        Send-Agent "fire on" | Out-Null
    }
}
