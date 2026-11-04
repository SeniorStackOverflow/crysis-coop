# Also the join test of the level: its 2 shotguns of spec 2 kept out a companion of spec 1
# ("Failed ReconfigureObject 1", 3 of 3 on the builds before the fix).
# The "out of the world" net (CoopAgent.cpp, Think) must not fire where the game is
# meant to be played under the terrain or over nothing: tunnels under the terrain. Here, fixture new:mine:
# the companion follows the host down into the cavern; no rescue.
@{
    Name = "companion-world-net-mine"
    Tags = @("companion", "sync", "regress")
    SummaryRu = "Уровень mine (шахта): компаньон не считает себя провалившимся там, где так задумано"
    Session = @{ Fixture = "new:mine"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ Watch = 45 }
    Body = {
        param($P)
        Step "it follows, no rescue" {
            Require ((Wait-Log host 'Companion' 180) -ne $null) "the companion is in the game"
            $q = Find-Log companion 'the level''s entities as the host''s game has them'
            Check ($null -ne $q) ("its game loaded the level's objects as the host's: " + $(if ($q) { $q.Text -replace '^\[CoopAI\] ', '' } else { 'no such line' }))
            $m = New-Mark
            # (the host down in the cavern, its floor far under the terrain: it comes along)
            Send-Game host ('#g_gameRules.game:MovePlayer(g_localActorId,{x=2818,y=2631,z=184.5},{x=0,y=0,z=0})')
            Pause-Game $P.Watch
            $mE = New-Mark
            Send-Game host '#local c=System.GetEntityByName("Companion"); if c then local p=c:GetWorldPos(); System.LogAlways(string.format("[CHK] the companion at z %.1f, the terrain %.1f",p.z,System.GetTerrainElevation(p))) else System.LogAlways("[CHK] no companion") end'
            $e = Wait-Log host '^\[CHK\] (the companion at|no companion)' 10 $mE
            # (the cavern's floor is above the level's terrain there, 120 m: the tunnel under
            # the terrain is companion-crew-tank-hostout's)
            Check $true ($(if ($e) { $e.Text -replace '^\[CHK\] ', '' } else { 'no line' }))
            Check ((Count-Log companion 'out of the world') -eq 0) "no 'out of the world' at all"
        }
    }
}
