# The "out of the world" net (CoopAgent.cpp, Think) must not fire where the game is
# meant to be played under the terrain or over nothing: the alien ship under the ice, zero gravity. Here, fixture new:core (a level whose
# weapons of spec 2 kept a companion of spec 1 out before; the level is also a join test):
# the companion follows the host for a while; no rescue. The line says how far under
# the terrain it was, so a run that never was under proves nothing.
@{
    Name = "companion-world-net-core"
    Tags = @("companion", "sync", "regress")
    SummaryRu = "Уровень core (корабль пришельцев): компаньон не считает себя провалившимся там, где так задумано"
    Session = @{ Fixture = "new:core"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ Watch = 45 }
    Body = {
        param($P)
        Step "it follows, no rescue" {
            Require ((Wait-Log host 'Companion' 180) -ne $null) "the companion is in the game"
            $q = Find-Log companion 'the level''s entities as the host''s game has them'
            Check ($null -ne $q) ("its game loaded the level's objects as the host's: " + $(if ($q) { $q.Text -replace '^\[CoopAI\] ', '' } else { 'no such line' }))
            $m = New-Mark
            Pause-Game $P.Watch
            $mE = New-Mark
            Send-Game host '#local c=System.GetEntityByName("Companion"); if c then local p=c:GetWorldPos(); System.LogAlways(string.format("[CHK] the companion at z %.1f, the terrain %.1f",p.z,System.GetTerrainElevation(p))) else System.LogAlways("[CHK] no companion") end'
            $e = Wait-Log host '^\[CHK\] (the companion at|no companion)' 10 $mE
            Check $true ($(if ($e) { $e.Text -replace '^\[CHK\] ', '' } else { 'no line' }))
            Check ((Count-Log companion 'out of the world') -eq 0) "no 'out of the world' at all"
        }
    }
}
