# A new game of this level with the companion: it comes in and stays. Its game (spec 1)
# loads the level's entities as the host's game (spec 3) has them: on Mine and Core
# weapons of spec 2 kept it out before ("Failed ReconfigureObject 1"), and on every level
# it now has props, lights and clouds it never had before. Waits a while in the level so
# that what they do to the network shows.
@{
    Name = "join-level-ascension"
    Tags = @("join", "companion", "levels")
    SummaryRu = "Новая игра на уровне ascension: ИИ-компаньон входит и остаётся в игре"
    Session = @{ Fixture = "new:ascension"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ Stay = 40 }
    Body = {
        param($P)
        Step "it is in the game and stays" {
            $m = New-Mark
            Pause-Game $P.Stay
            Check ((Count-Log host 'Disconnect ' $m) -eq 0) "nobody fell out of the game"
            Check ((Count-Log companion 'Disconnect ' $m) -eq 0) "its game stayed connected"
            $q = Find-Log companion 'the level''s entities as the host''s game has them'
            Check ($null -ne $q) ($(if ($q) { $q.Text -replace '^\[CoopAI\] ', '' } else { 'its entities not as the host''s' }))
            $mE = New-Mark
            Send-Game host '#local c=System.GetEntityByName("Companion"); if c then local p=c:GetWorldPos(); System.LogAlways(string.format("[CHK] the companion at %.1f %.1f %.1f, the terrain %.1f, %.1f m from the host",p.x,p.y,p.z,System.GetTerrainElevation(p),c:GetDistance(g_localActorId))) else System.LogAlways("[CHK] no companion") end'
            $e = Wait-Log host '^\[CHK\] (the companion at|no companion)' 10 $mE
            Check ($e -and $e.Text -match 'the companion at') ($(if ($e) { $e.Text -replace '^\[CHK\] ', '' } else { 'no line' }))
            Check ((Count-Log companion 'out of the world') -eq 0) "never out of the world"
        }
    }
}
