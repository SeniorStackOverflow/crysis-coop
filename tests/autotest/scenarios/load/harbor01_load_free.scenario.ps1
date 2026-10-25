# The user's campaign "checking" as he left it on 2026-10-24 (fixture
# harbor1024, checkpoint harbor_01): 0.11.46 saved it while the host was still
# staged by Harbor's intro (the unlock had gone to the companion, see
# harbor_intro_free) - CPlayer::Serialize brings a saved staging back, so every
# Continue of it locked the host again ("no_move"), with no intro left to free
# him. Here as he plays it: the campaign is continued at harbor_01, the AI
# companion joins after the load; the host's input state (the action filters:
# coop_test_key presses go round them) and then he walks (the physics: not
# frozen otherwise). Expected on 0.11.46: the host's input keeps "no_move"
# after the load: FAIL. Fixed: "[CoopStage] the save had Nomad staged
# (locked): not brought back", no "no_move" before and after the companion
# came, the host walks: PASS.
@{
    Name = "harbor01-load-free"
    Tags = @("load", "story", "regress")
    SummaryRu = "Кампания пользователя на harbor_01 (сохранена с блокировкой вступления, 24.10): после Continue и входа компаньона хост может двигаться - сохранённый no_move не возвращается"
    Session = @{ Fixture = "save:harbor1024"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ Settle = 8; JoinWithin = 180; Walk = 4; MinWalk = 3 }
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
        function Test-Free($s, [string]$Tag) {
            Check ($s -and $s.Filters -notmatch '\bno_move\b' -and $s.Player -eq 1) ("$Tag`: no lock on the host's moves - no 'no_move', the player's keys on (" + $(if ($s) { $s.Text } else { 'no line' }) + ")")
            # (collider=1: Disabled - no ground under his feet; an old build logs none)
            Check ($s -and $s.Text -notmatch 'collider=1\b') ("$Tag`: the host's collider is on (" + $(if ($s) { $s.Text } else { 'no line' }) + ")")
        }
        Step "harbor_01 continued: the host is free to move" {
            $c = Find-Log host 'continuing campaign "checking": harbor, checkpoint (\S+)'
            Require ($c -and $c.Match.Groups[1].Value -eq 'harbor_01') ("the campaign was continued at harbor_01 (" + $(if ($c) { $c.Match.Groups[1].Value } else { 'no continue line' }) + ")")
            Send-Game host "coop_god 1"
            Pause-Game $P.Settle
            $stage = @(Find-Log host '^\[CoopStage\] .*' -All | ForEach-Object { $_.Text -replace '^\[CoopStage\] ', '' })
            Check $true ("staging: " + $(if ($stage.Count) { $stage -join '; ' } else { 'no [CoopStage] line' }))
            $a = Get-Input "after the load"
            Require ($null -ne $a) "the host's input state came back"
            Test-Free $a "after the load"
        }
        Step "the companion joins: the host still free, and he walks" {
            $join = Wait-Log host 'revived Companion|renamed to (\$\d)?Companion' $P.JoinWithin $ready
            Require ($null -ne $join) "the companion came into the game"
            Pause-Game 5
            $b = Get-Input "with the companion"
            Test-Free $b "with the companion in the game"
            # (north, as after the intro: westward something stops him once his collider is on)
            Send-Game host '#g_localActor:SetAngles({x=0,y=0,z=0})'
            Pause-Game 0.5
            $p0 = Get-HostPos "before the walk"
            Send-Game host "coop_test_key moveforward 1"
            Pause-Game $P.Walk
            Send-Game host "coop_test_key moveforward 0"
            Pause-Game 1
            $p1 = Get-HostPos "after the walk"
            $d = if ($p0 -and $p1) { [Math]::Sqrt([Math]::Pow($p1.X - $p0.X, 2) + [Math]::Pow($p1.Y - $p0.Y, 2)) } else { -1 }
            Check ($d -ge $P.MinWalk) ("the host walked ({0:N1} m in {1} s, at least {2})" -f $d, $P.Walk, $P.MinWalk)
            # (the user's game of 2026-10-25: he walked on the air at the intro's height)
            Check ($p1 -and $null -ne $p1.Floor -and ($p1.Z - $p1.Floor) -lt 0.6 -and ($p1.Z - $p1.Floor) -gt -0.6) ("after the walk the host stands on the ground, not on the air (" + $(if ($p1) { $p1.Text + $(if ($null -ne $p1.Floor) { "; {0:N2} m over the floor" -f ($p1.Z - $p1.Floor) } else { "" }) } else { 'no line' }) + "; before: " + $(if ($p0) { $p0.Text } else { 'no line' }) + ")")
        }
    }
}
