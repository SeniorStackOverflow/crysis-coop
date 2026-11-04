# The vault over a fence (companion-fence-gate) on the walk to a downed teammate:
# nobody is put next to him on that way, so a fence there kept it from him for good.
# Its view is the climb's while it climbs, across the fence: the revive walk's look
# at the body turned it away and it never jumped, 6 s and 6 s more at the gate with
# no jump at all, whenever the body lay more than 26 degrees off straight across (the
# review). Here, fixture harbor1025: the host down 10 m past the closed gate, 40
# degrees off. Expected before: no jump, he stays down: FAIL. Fixed: over, revived.
@{
    Name = "companion-fence-revive"
    Tags = @("companion", "movement", "revive", "regress")
    SummaryRu = "Хост упал за закрытыми воротами под углом: компаньон перепрыгивает их и поднимает его"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ From = @(2405.0, 3024.0); Body = @(2413.4, 3037.3); GateY = 3027.3; Within = 45 }
    Body = {
        param($P)
        Step "the companion south of the gate, the host north of it" {
            Send-Game host "coop_god 1"
            Pause-Game 6
            $mK = New-Mark
            Send-Game host ('#local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=2405,y=3030,z=102},300) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] others shot: "..k)')
            [void](Wait-Log host '^\[CHK\] others shot: (\d+)' 10 $mK)
            Send-Agent "hold" | Out-Null
            Send-Agent "fire hold" | Out-Null
            $c = $P.From; $b = $P.Body
            Send-Game host ('#local c=System.GetEntityByName("Companion"); local function g(x,y) return {x=x,y=y,z=System.GetTerrainElevation({x=x,y=y,z=0})+0.4} end; g_gameRules.game:MovePlayer(g_localActorId,g(' + $b[0] + ',' + $b[1] + '),{x=0,y=0,z=0}); g_gameRules.game:MovePlayer(c.id,g(' + $c[0] + ',' + $c[1] + '),{x=0,y=0,z=0})')
            Pause-Game 1
            Send-Game companion ('#System.GetEntity(g_localActorId):SetWorldPos({x=' + $c[0] + ',y=' + $c[1] + ',z=System.GetTerrainElevation({x=' + $c[0] + ',y=' + $c[1] + ',z=0})+0.4})')
            Pause-Game 1
            Send-Agent "hold" | Out-Null
            Pause-Game 3
            Start-Watch @()
            Pause-Game 1
            $w = @(Get-Watch $null)
            Require ($w.Count -ge 1 -and $w[-1].Y -lt $P.GateY) ("south of the gate ({0:N1})" -f $(if ($w.Count) { $w[-1].Y } else { 0 }))
        }
        Step "the host down beyond it: it goes over and revives him" {
            $m = New-Mark
            Send-Agent "free" | Out-Null
            Send-Game host "coop_god 0", "coop_test_kill Nomad"
            Pause-Game 1
            Send-Game host "coop_god 1"
            $up = Wait-Log host 'revived Nomad|Nomad is up again' $P.Within $m
            Stop-Watch
            $climb = Find-Log companion 'climbs [\d.]+ m \(over what is in the way\)' $m
            $done = Find-Log companion 'over the [\d.]+ m in the way after (\d+) jump' $m
            $fail = Find-Log companion 'could not climb' $m
            Check ($null -ne $climb) ("it went for it: " + $(if ($climb) { $climb.Text -replace '^\[CoopAgent\] ', '' } else { 'no climb' }))
            Check ($null -ne $done) ("over: " + $(if ($done) { $done.Text -replace '^\[CoopAgent\] ', '' } else { 'no such line' }))
            Check ($null -eq $fail) ($(if ($fail) { $fail.Text -replace '^\[CoopAgent\] ', '' } else { 'no failed climb' }))
            Check ($null -ne $up) "it revived him within $($P.Within) s"
        }
        Send-Agent "fire on" | Out-Null
    }
}
