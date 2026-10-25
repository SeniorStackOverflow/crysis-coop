# The user's game of 2026-10-24 (0.11.46 + the companion's fire fix, Game.log
# 2569-3256): Rescue finished, Harbor loaded; the intro (graph
# FG_cine_1_harborAttack, server only) stages the player once he is beamed in
# - Game:PlayerStaging 816, LockPlayer 1: the action filter "no_move" on - and
# unstages him when cine_1_p3_harborAttack_player is Done (820, LockPlayer
# 0). The companion came along from Rescue and joined during the intro. The
# staging node acted on the graph's player (Game:LocalPlayer: the living
# player closest to the graph's entity, not in a spectator mode - the host
# was, in the cutscene): the lock went to the host, the unlock to the
# companion's copy, where CPlayer::StagePlayer does nothing (local player
# only). "Nomad filters: no_move" from then on: he could not move at all.
# Here as there: a new game on Rescue, the companion joins, then the level
# ends as Rescue's last graph ends it (g_gameRules:EndLevel, next level
# harbor): the companion comes along and joins during Harbor's intro (a
# companion started on Harbor itself joins only after it). Expected on 0.11.46:
# after the intro the host's input keeps "no_move" (the [CoopInput] lines;
# coop_test_key presses go round the action filters, they would move him):
# FAIL. Fixed: the unlock goes to the player the graph staged ("[CoopStage]
# unstaged Nomad (free; the graph's player Companion)"), no "no_move": PASS.
@{
    Name = "harbor-intro-free"
    Tags = @("load", "story", "regress")
    SummaryRu = "Rescue -> Harbor с компаньоном (игра 24.10): вступление Harbor блокирует хоста (no_move), компаньон входит во время него - после вступления блокировка снята, хост может двигаться"
    Session = @{ Fixture = "new:rescue"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ CompanionWithin = 240; LoadWithin = 180; JoinWithin = 120; IntroWithin = 150; After = 4; Walk = 4 }
    Body = {
        param($P)
        $ready = (Get-Boot).Marks.Ready
        function Get-Input([string]$Tag) {
            $m = New-Mark
            Send-Game host "coop_test_input_state"
            $l = Wait-Log host '^\[CoopInput\] Nomad filters:(.*) \| maps vehicle=(-?\d) player=(-?\d)' 12 $m
            if (-not $l) { return $null }
            return [pscustomobject]@{ Filters = $l.Match.Groups[1].Value.Trim(); Player = [int]$l.Match.Groups[3].Value; Text = ($l.Text -replace '^\[CoopInput\] ', '') }
        }

        # where the host is and the floor under him (terrain or static, 20 m down)
        function Get-HostPos([string]$Tag) {
            $m = New-Mark
            Send-Game host ('#local p=System.GetEntity(g_localActorId):GetWorldPos(); local f=nil; if Physics.RayWorldIntersection({x=p.x,y=p.y,z=p.z+0.5},{x=0,y=0,z=-20},1,ent_terrain+ent_static,g_localActorId,nil,g_HitTable)>0 and g_HitTable[1] and g_HitTable[1].pos then f=g_HitTable[1].pos.z end; System.LogAlways(string.format("[CHK] host ' + $Tag + ': %.2f %.2f %.2f floor %s",p.x,p.y,p.z,f and string.format("%.2f",f) or "none"))')
            $l = Wait-Log host ('^\[CHK\] host ' + [regex]::Escape($Tag) + ': (-?[\d.]+) (-?[\d.]+) (-?[\d.]+) floor (none|-?[\d.]+)$') 5 $m
            if (-not $l) { return $null }
            $f = $l.Match.Groups[4].Value
            return [pscustomobject]@{ X = [double]$l.Match.Groups[1].Value; Y = [double]$l.Match.Groups[2].Value; Z = [double]$l.Match.Groups[3].Value; Floor = $(if ($f -eq 'none') { $null } else { [double]$f }); Text = ($l.Text -replace '^\[CHK\] ', '') }
        }
        Step "Rescue with the companion, then the level ends: on to Harbor" {
            Send-Game host "coop_god 1"
            $in = Wait-Log host 'renamed to (\$\d)?Companion|revived Companion' $P.CompanionWithin $ready
            Require ($null -ne $in) "the companion came into the game on Rescue"
            Pause-Game 5
            $script:hiEnd = New-Mark
            Send-Game host '#g_gameRules:EndLevel({nextlevel="harbor"})'
            Require ($null -ne (Wait-Log host '^\[Coop\] changing map to multiplayer/tia/coop_harbor' 20 $script:hiEnd)) "Rescue ended, the level changes to Harbor"
        }
        Step "Harbor's intro; the companion joins during it" {
            $m = $script:hiEnd
            $start = Wait-Log host '^\[CoopCutscene\] cine_1_p1_harborAttack started' $P.LoadWithin $m
            Require ($null -ne $start) "Harbor's intro started (cine_1_p1_harborAttack)"
            # (its first line in Harbor: after the intro's start)
            $join = $null
            $until = (Get-Date).AddSeconds($P.JoinWithin)
            while (-not $join -and (Get-Date) -lt $until) {
                $join = @(Find-Log host 'revived Companion|renamed to (\$\d)?Companion' $m -All | Where-Object { $_.No -gt $start.No }) | Select-Object -First 1
                if (-not $join) { Pause-Game 1 }
            }
            Require ($null -ne $join) "the companion came into Harbor"
            $end = Find-Log host '^\[CoopCutscene\] cine_1_p3_harborAttack_player ended' $m
            Require ($join.No -gt $start.No -and (-not $end -or $end.No -gt $join.No)) "it came in during the intro (as in the user's game)"
            $i = Get-Input "in the intro"
            Check $true ("in the intro: " + $(if ($i) { $i.Text } else { 'no line' }))
        }
        Step "the intro's end: the host is free to move" {
            $m = $script:hiEnd
            $end = Wait-Log host '^\[CoopCutscene\] cine_1_p3_harborAttack_player ended' $P.IntroWithin $m
            Require ($null -ne $end) "the intro ended (cine_1_p3_harborAttack_player)"
            [void](Wait-Log host '^\[CoopCutscene\] black_bars ended' 15 $m)
            Pause-Game $P.After
            $stage = @(Find-Log host '^\[CoopStage\] .*' $m -All | ForEach-Object { $_.Text -replace '^\[CoopStage\] ', '' })
            Check $true ("staging: " + $(if ($stage.Count) { $stage -join '; ' } else { 'no [CoopStage] line (an old build)' }))
            $a = Get-Input "after the intro"
            Require ($null -ne $a) "the host's input state came back"
            Pause-Game 5
            $b = Get-Input "5 s later"
            foreach ($x in @(@("right after the intro", $a), @("5 s later", $b))) {
                $s = $x[1]
                Check ($s -and $s.Filters -notmatch '\bno_move\b' -and $s.Filters -notmatch '\bcutscene\b' -and $s.Player -eq 1) ("$($x[0]): no lock on the host's moves - no 'no_move', no cutscene filter, the player's keys on (" + $(if ($s) { $s.Text } else { 'no line' }) + ")")
                # (collider=1: Disabled - the intro's, given back to the companion: the host walked on the air, 2026-10-25)
                Check ($s -and $s.Text -notmatch 'collider=1\b') ("$($x[0]): the host's collider is on (" + $(if ($s) { $s.Text } else { 'no line' }) + ")")
            }
            # he walks (coop_test_key: round the action filters) and stays on the ground
            Send-Game host '#g_localActor:SetAngles({x=0,y=0,z=0})'
            Pause-Game 0.5
            $p0 = Get-HostPos "before the walk"
            Send-Game host "coop_test_key moveforward 1"
            Pause-Game $P.Walk
            Send-Game host "coop_test_key moveforward 0"
            Pause-Game 1
            $p1 = Get-HostPos "after the walk"
            $d = if ($p0 -and $p1) { [Math]::Sqrt([Math]::Pow($p1.X - $p0.X, 2) + [Math]::Pow($p1.Y - $p0.Y, 2)) } else { -1 }
            Check $true ("the walk: {0:N1} m in {1} s" -f $d, $P.Walk)
            Check ($p1 -and $null -ne $p1.Floor -and ($p1.Z - $p1.Floor) -lt 0.6 -and ($p1.Z - $p1.Floor) -gt -0.6) ("after the walk the host stands on the ground, not on the air (" + $(if ($p1) { $p1.Text + $(if ($null -ne $p1.Floor) { "; {0:N2} m over the floor" -f ($p1.Z - $p1.Floor) } else { "" }) } else { 'no line' }) + "; before: " + $(if ($p0) { $p0.Text } else { 'no line' }) + ")")
        }
    }
}
