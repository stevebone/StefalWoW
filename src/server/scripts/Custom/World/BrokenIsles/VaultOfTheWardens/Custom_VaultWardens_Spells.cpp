/*
 * This file is part of the Stefal WoW Project.
 * It is designed to work exclusively with the TrinityCore framework.
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation; either version 2 of the License, or (at your
 * option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for
 * more details.
 *
 * This code is provided for personal and educational use within the
 * Stefal WoW Project. It is not intended for commercial distribution,
 * resale, or any form of monetization.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program. If not, see <http://www.gnu.org/licenses/>.
 */

#include "Creature.h"
#include "ObjectGuid.h"
#include "Player.h"
#include "Random.h"
#include "ScriptMgr.h"
#include "SpellAuras.h"
#include "SpellScript.h"
#include "Unit.h"

#include "Custom_VaultWardens_Defines.h"

namespace Scripts::Custom::VaultOfTheWardens
{
    // 191029 - Throwing Blade (warden SAIs cast it while out of melee range)
    // Both DUMMY effects hold a blade-missile spell id in their base points
    // (Effect 0 -> 190898, Effect 1 -> 191026, both TRIGGER_MISSILE at a unit
    // target). Retail throws ONE blade per target - the sniffed pairs are
    // always 191029 + a single variant, never both - so effect 0 rolls the
    // pick and effect 1's dummy does nothing.
    class spell_vault_throwing_blade : public SpellScript
    {
        void CastBladeVariant(SpellEffIndex /*effIndex*/)
        {
            if (Unit* target = GetHitUnit())
                GetCaster()->CastSpell(target, urand(0, 1) ? Spells::ThrowingBladeMissile : Spells::ThrowingBladeMissileAlt, true);
        }

        void Register() override
        {
            OnEffectHitTarget += SpellEffectFn(spell_vault_throwing_blade::CastBladeVariant, EFFECT_0, SPELL_EFFECT_DUMMY);
        }
    };

    // 133508 - Fel Infusion (quest 38689 soul-absorb aura, applied on accept)
    // Sniffed chain: dead demons release souls (their own 133578 death cast),
    // the player then casts 202154 Fill Fel which parents one 133511 kill
    // credit per absorbed soul - bursts of ~8-13 while packs died nearby.
    // Aura heartbeat is 5.2s; skipping one tick spaces the sweeps to ~10s,
    // matching the sniffed Fill Fel cadence (~10-25s). _absorbedSouls keeps
    // each corpse from yielding more than one fragment for this player.
    class spell_vault_fel_infusion : public AuraScript
    {
        void SweepSouls()
        {
            if (++_sweepTicks < 2) // every other heartbeat -> ~10s sweep
                return;
            _sweepTicks = 0;

            Unit* owner = GetUnitOwner();
            Player* player = owner->ToPlayer();
            if (!player)
                return;

            // retail emits no kill-credit casts once the objective is filled
            if (player->GetQuestStatus(Quests::FelInfusion) != QUEST_STATUS_INCOMPLETE)
                return;

            std::vector<Creature*> souls;
            for (uint32 entry : { Creatures::SavageFelstalker, Creatures::FelShocktrooper })
            {
                std::list<Creature*> found;
                owner->GetCreatureListWithEntryInGrid(found, entry, 50.0f);
                for (Creature* creature : found)
                    if (!creature->IsAlive() && _absorbedSouls.insert(creature->GetGUID()).second)
                        souls.push_back(creature);
            }

            if (souls.empty())
                return;

            owner->CastSpell(owner, Spells::FillFel, true);
            for (Creature* soul [[maybe_unused]] : souls)
                owner->CastSpell(owner, Spells::FelInfusionKillCredit, true);
            // 133509 Fill Fel Bar - child of the Fill Fel cast on retail,
            // energizes the alternate power bar by the wave's soul count
            owner->CastSpell(owner, Spells::FillFelBar, CastSpellExtraArgs(TRIGGERED_FULL_MASK)
                .AddSpellMod(SPELLVALUE_BASE_POINT0, int32(souls.size())));
        }

        void Register() override
        {
            OnHeartbeat += AuraHeartbeatFn(spell_vault_fel_infusion::SweepSouls);
        }

        uint32 _sweepTicks = 0;
        GuidUnorderedSet _absorbedSouls;
    };

    // 223661 - Stop Gul'dan: Quest Accept (quest 40253's SourceSpellID, cast by
    // the player on accept - its KILL_CREDIT2 -> objective 99303 effect is
    // native spell data). The hidden 1s DUMMY aura on effect 0 is retail's
    // scripted delay: when it expires the player self-casts 187864 "Play
    // Scene" -> scene 1016 (sniffed 18:54:13 cast -> 18:54:14 aura remove +
    // 187864 cast).
    class spell_vault_stop_guldan_accept : public AuraScript
    {
        void OnRemove(AuraEffect const* /*aurEff*/, AuraEffectHandleModes /*mode*/)
        {
            if (GetTargetApplication()->GetRemoveMode() != AURA_REMOVE_BY_EXPIRE)
                return;

            GetTarget()->CastSpell(GetTarget(), Spells::StopGuldanPlayScene, true);
        }

        void Register() override
        {
            AfterEffectRemove += AuraEffectRemoveFn(spell_vault_stop_guldan_accept::OnRemove, EFFECT_0, SPELL_AURA_DUMMY, AURA_EFFECT_HANDLE_REAL);
        }
    };

    // 210439 - Stop Gul'dan!: Crusher Dies 01 (Generic Bunny self-cast when the
    // second brute dies). Its only effect FORCE_CASTs 210446 "Taking Power 01"
    // which is absent from the 7.0.5 client spell data - the core's cast
    // fizzles - so this reproduces 210446's job: every player in the arena
    // gains the Taking Power ritual aura (sniffed SMSG_AURA_UPDATE on the
    // player in the same batch).
    class spell_vault_crusher_dies : public SpellScript
    {
        void ApplyTakingPower()
        {
            std::list<Player*> players;
            GetCaster()->GetPlayerListInGrid(players, 100.0f);
            for (Player* player : players)
                player->AddAura(Spells::TakingPower, player);
        }

        void Register() override
        {
            AfterCast += SpellCastFn(spell_vault_crusher_dies::ApplyTakingPower);
        }
    };

    // 210467 - Taking Power (3s ritual aura on the player). Retail credits
    // quest objective 280751 "Crusher & Sledge slain & power taken" (kill
    // credit 106241) exactly when the aura expires - the sniffed
    // SMSG_QUEST_UPDATE_ADD_CREDIT + UPDATE_COMPLETE pair lands ~3s after the
    // aura update. Its PERIODIC_TRIGGER -> 210461 corpse-beam casts are native.
    class spell_vault_taking_power : public AuraScript
    {
        void OnRemove(AuraEffect const* /*aurEff*/, AuraEffectHandleModes /*mode*/)
        {
            if (Player* player = GetTarget()->ToPlayer())
                player->KilledMonsterCredit(KillCredits::PowerTaken, ObjectGuid::Empty);
        }

        void Register() override
        {
            AfterEffectRemove += AuraEffectRemoveFn(spell_vault_taking_power::OnRemove, EFFECT_0, SPELL_AURA_PERIODIC_TRIGGER_SPELL, AURA_EFFECT_HANDLE_REAL);
        }
    };
}

void AddSC_custom_vault_wardens_spells()
{
    using namespace Scripts::Custom::VaultOfTheWardens;

    RegisterSpellScript(spell_vault_throwing_blade);
    RegisterSpellScript(spell_vault_fel_infusion);
    RegisterSpellScript(spell_vault_stop_guldan_accept);
    RegisterSpellScript(spell_vault_crusher_dies);
    RegisterSpellScript(spell_vault_taking_power);
}
