#include "MythicTags_GAS.h"

UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATE_DEAD, "GAS.State.Dead", "The entity is dead");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATE_DYING, "GAS.State.Dying", "The entity is dying");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATE_DOWNED, "GAS.State.Downed", "Co-op down state: incapacitated but revivable (bleeds out if not revived)");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATE_INCOMBAT, "GAS.State.InCombat", "The entity was damaged recently");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATE_GUARDING, "GAS.State.Guarding", "The equipped weapon is held in defense.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATE_SPRINTING, "GAS.State.Sprinting", "The entity is sprinting");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATE_EXHAUSTED, "GAS.State.Exhausted", "Winded: out of stamina from sprinting — the sprint speed bonus is suppressed until stamina recovers");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATE_MOVING, "GAS.State.Moving",
                               "Replicated: the pawn is travelling across the ground; drops after StillGraceSeconds without motion");

UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATE_HEALTH, "GAS.State.Health", "Parent of the health bands an entity currently sits in");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATE_HEALTH_CRITICAL, "GAS.State.Health.Critical", "At death's door");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATE_HEALTH_LOW, "GAS.State.Health.Low", "Badly hurt");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATE_HEALTH_WOUNDED, "GAS.State.Health.Wounded", "Has taken a meaningful wound");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATE_HEALTH_UNHURT, "GAS.State.Health.Unhurt", "Effectively untouched");

UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_DEBUFF, "GAS.Debuff", "Parent category for all debuffs");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_DEBUFF_BLEEDING, "GAS.Debuff.Bleeding", "The entity is bleeding and taking damage over time");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_DEBUFF_BURNING, "GAS.Debuff.Burning", "The entity is burning and taking damage over time");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_DEBUFF_POISONED, "GAS.Debuff.Poisoned", "The entity is poisoned and taking damage over time");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_DEBUFF_STUNNED, "GAS.Debuff.Stunned", "The entity is stunned and cannot act");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_DEBUFF_STAGGER, "GAS.Debuff.Stunned.Stagger", "A broken stance prevents acting until the stagger ends.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_BUFF, "GAS.Buff", "Beneficial conditions on a participant.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_BUFF_POISE_GRACE, "GAS.Buff.PoiseGrace", "A recovered stance resists another break.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATUS_BURN, "Status.Type.Burn", "Fire damage over time.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATUS_POISON, "Status.Type.Poison", "Poison damage over time.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATUS_BLEED, "Status.Type.Bleed", "Blood loss over time.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATUS_SLOW, "Status.Type.Slow", "Slower movement for a while.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATUS_FREEZE, "Status.Type.Freeze", "Frozen in place for a moment.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATUS_STUN, "Status.Type.Stun", "Unable to act for a moment.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATUS_IS_POISONED, "Status.State.Poisoned", "Carries poison that a reaction can use.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_REACTION_EXPLOSIVE_TOXIN, "Reaction.ExplosiveToxin", "Fire that sets off poison.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATUS_STAGGER, "Status.Type.Stagger", "Blows that break poise apply Stagger.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATUS_POISE_GRACE, "Status.Type.PoiseGrace", "Breaking poise starts the recovery window.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATUS_RUNE, "Status.Rune", "Conditions a rune holds on its wearer and ends itself.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_DEBUFF_SLOWED, "GAS.Debuff.Slowed", "The entity is slowed and moves at a reduced speed");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_DEBUFF_WEAKENED, "GAS.Debuff.Weakened", "The entity is weakened and deals reduced damage");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_DEBUFF_FROZEN, "GAS.Debuff.Frozen", "The entity is frozen and cannot act");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_DEBUFF_TERRIFIED, "GAS.Debuff.Terrified", "The entity is terrified and receives increased damage");

UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_BUFF_HEALING, "GAS.Buff.Healing", "The entity is healing and gaining health over time");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_BUFF_RAGE, "GAS.Buff.Rage", "The entity is enraged and deals increased damage");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_BUFF_HASTE, "GAS.Buff.Haste", "The entity is hasted and moves at an increased speed");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_BUFF_FORTIFY, "GAS.Buff.Fortify", "Fortify reduces incoming damage by the fraction in Combat settings.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_BUFF_ENLIGHTEN, "GAS.Buff.Enlighten", "The entity is enlightened and gains increased proficiency XP");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_BUFF_INVINCIBLE, "GAS.Buff.Invincible", "The entity is invincible and cannot be damaged");

UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_BUFF_GAMEPLAY_CONDUIT_OF_LIGHTNING, "GAS.Buff.Gameplay.ConduitOfLightning",
                               "The entity is a conduit of lightning and deals increased damage");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_BUFF_GAMEPLAY_GAMBIT, "GAS.Buff.Gameplay.Gambit", "Every 10 second, a random buff is applied to the entity");

UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_ABILITY_HEAL, "GAS.Ability.Heal", "The entity heals another entity");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_ABILITY_TYPE_SKILL, "GAS.Ability.Type.Skill", "Marks an outgoing hit as delivered by a skill");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(ACTION_REACH, "Ability.Action.Reach", "Delivery range used by action rules");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(ACTION_REACH_MELEE, "Ability.Action.Reach.Melee", "Contact within melee reach");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(ACTION_REACH_RANGED, "Ability.Action.Reach.Ranged", "Contact at range");

UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_SETBYCALLER_GENERIC, "SetByCaller.Generic", "Generic SetByCaller tag to use when no other tag is appropriate");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_SETBYCALLER_DAMAGE, "SetByCaller.Damage", "Used by effects that deal damage");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_SETBYCALLER_HEAL, "SetByCaller.Heal", "Used by effects that heal");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_SETBYCALLER_DURATION, "SetByCaller.Duration", "When an effect has a duration, this tag is used to set the duration");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_SETBYCALLER_COOLDOWN, "SetByCaller.Cooldown", "Cooldown SetByCaller tag");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_SETBYCALLER_COST, "SetByCaller.Cost", "Cost SetByCaller tag");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_SETBYCALLER_RANGE, "SetByCaller.Range", "Distance, Radius, or generic Area of Effect");

UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_PIPELINE_DEATH_HANDLED, "GAS.Pipeline.Death.Handled",
                               "Indicates that death has been handled and further death processing should be skipped");


UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_EVENT_HITBOX, "GAS.Event.Hitbox", "Event called when owner's animation's hitbox overlaps with another entity");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(TAG_Event_ApplyStatus, "Event.ApplyStatus", "A status landed on a target with its applier and reaction context");

UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_EVENT_DMG_PRE, "GAS.Event.Dmg.Pre", "Event called before owner deals damage to another entity");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_EVENT_DMG_DELIVERED, "GAS.Event.Dmg.Delivered", "Event called when owner deals damage to another entity");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_HIT_DIRECTWEAPON, "GAS.Hit.DirectWeapon", "Hit made by the weapon that granted the attack.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_HIT_NATURALATTACK, "GAS.Hit.NaturalAttack", "Hit from an NPC using its own body.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_HIT_SKILL, "GAS.Hit.Skill", "Damage from a committed skill action.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_HIT_TALENT, "GAS.Hit.Talent", "Damage from a talent granted by equipment.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_HIT_PERIODIC, "GAS.Hit.Periodic", "Tick from a status owned by the target ASC.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_DAMAGE_ELEMENTAL, "GAS.Damage.Elemental", "Action facet for a hit made of elemental energy.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_HIT_ENVIRONMENT, "GAS.Hit.Environment", "Damage from a world source.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_HIT_ENVIRONMENT_KILLZ, "GAS.Hit.Environment.KillZ", "A body crossed the world's lower boundary.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_HIT_SELF, "GAS.Hit.Self", "Damage the actor spends on its own action.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_MEASURE_HEALTH_FRACTION, "GAS.Measure.HealthFraction",
                               "Current health divided by maximum health, from zero to one, at the start of an event.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_MEASURE_HEALTH_LOST, "GAS.Measure.HealthLost",
                               "Health removed by this hit in points, after shielding. Damage past zero does not count.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_MEASURE_SHIELD_ABSORBED, "GAS.Measure.ShieldAbsorbed",
                               "Points of damage the shield absorbed on this hit. Zero means no absorption.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_MEASURE_OTHER_FACING_OWNER, "GAS.Measure.OtherFacingOwner",
                               "Where the listener stands relative to the other participant. -1 directly behind, 0 alongside, 1 directly in front. Missing without a direction.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_MEASURE_IMPACT_FACING, "GAS.Measure.ImpactFacing",
                               "Direction of arrival relative to the recipient. -1 directly behind, 0 across, 1 head on. Missing without a direction.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_MEASURE_IMPACT_DISTANCE, "GAS.Measure.ImpactDistance",
                               "Distance in centimetres from trace start to contact, or between subjects when there is no trace.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_HIT_CRITICAL, "GAS.Hit.Critical",
                               "Rides on a damage event when the hit was critical, so a talent can gate on one");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_HIT_RUNE, "GAS.Hit.Rune", "Parent of the hit tags a rune stamps on an outgoing hit");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_HIT_RUNE_FIRSTSTRIKE, "GAS.Hit.Rune.FirstStrike",
                               "Rides on a damage event when a first-strike rune empowered the hit");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_HIT_RUNE_RIPOSTE, "GAS.Hit.Rune.Riposte",
                               "Rides on the counter-hit a parry returns to the attacker (Riposte)");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_HIT_RUNE_SLAM, "GAS.Hit.Rune.Slam",
                               "Rides on the ground-slam hit a heavy landing deals (Ridgebreaker)");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_HIT_RUNE_DEBT, "GAS.Hit.Rune.Debt",
                               "Rides on the owed wounds that land at once when the ember goes out (Last Ember)");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_HIT_RUNE_TOLL, "GAS.Hit.Rune.Toll",
                               "Rides on the health a harvest swing costs its owner (Ironbark Pact)");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_HIT_FALL, "GAS.Hit.Fall",
                               "Rides on fall damage so its number, Dmg.Received and PreDeath know the source");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_EVENT_DMG_RECEIVED, "GAS.Event.Dmg.Received", "Event called when owner receives damage from another entity");

UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_EVENT_DEATH_PRE, "GAS.Event.PreDeath",
                               "First event in the death pipeline, i.e. a talent could give owner 'GAS_PIPELINE_DEATH_HANDLED' tag");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_EVENT_DEATH, "GAS.Event.Death", "Event called when owner dies");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_EVENT_DEATH_POST, "GAS.Event.PostDeath",
                               "Last event in the death pipeline, i.e. a talent could remove 'GAS_PIPELINE_DEATH_HANDLED' tag from owner");

UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_EVENT_KILL, "GAS.Event.Kill", "Event called when owner kills another entity");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_SIGNAL_SHIELD_ABSORBED, "Shield.Absorbed", "An ability shield absorbed a hit");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_SIGNAL_LOOT_CREDIT, "Loot.Credit", "A kill awards the owner loot");

UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_EVENT_HEAL_DELIVERED, "GAS.Event.Heal.Delivered", "Event called when owner heals another entity");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_EVENT_HEAL_RECEIVED, "GAS.Event.Heal.Received", "Event called when owner is healed by another entity");

UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_EVENT_ATTACK_BEGIN, "GAS.Event.Attack.Begin", "Event called when owner's attack begins");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_EVENT_ATTACK_END, "GAS.Event.Attack.End", "Event called when owner's attack ends");

UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_EVENT_SKILL_BEGIN, "GAS.Event.Skill.Begin",
                               "A skill began. InstigatorTags carry the ability's own tags, Skill.* among them.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_EVENT_SKILL_END, "GAS.Event.Skill.End",
                               "A skill finished. InstigatorTags carry the ability's own tags, Skill.* among them.");

UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_EVENT_DMG_DESTRUCTIBLE, "GAS.Event.Dmg.Destructible", "Event called when the owner's attack hits a destructible object");

UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_EVENT_ITEM_ACQUIRED, "GAS.Event.Item.Acquired",
                               "Fired server-side on a player's ASC when they genuinely acquire item(s). EventMagnitude = quantity; TargetTags carries the item's ItemType. Drives 'collect N' objectives.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_EVENT_REACHED_LOCATION, "GAS.Event.ReachedLocation",
                               "Fired server-side on a player's ASC each time they walk into a landmark or a quest location. TargetTags carries the place's LocationTag. Drives non-combat 'reach/visit X' objectives.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_EVENT_TALKED_TO_NPC, "GAS.Event.TalkedToNPC",
                               "Fired server-side on a player's ASC when they talk to a quest-relevant NPC. TargetTags carries the NPC's QuestNpcTag. Drives non-combat 'talk to X' objectives.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_EVENT_ITEM_USED, "GAS.Event.Item.Used",
                               "Fired server-side on a player's ASC when they USE/consume an item (the generic consumable ability). EventMagnitude = quantity; TargetTags carries the item's ItemType. Drives 'use N <type>' objectives (distinct from 'collect N').");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_EVENT_ITEM_EQUIPPED, "GAS.Event.Item.Equipped",
                               "Fired server-side on a player's ASC on the first genuine weapon equip (per-item SaveGame marker suppresses save-restore re-fires). TargetTags carries the item's ItemType. Drives 'equip N <type>' objectives.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_EVENT_MOVED, "GAS.Event.Moved",
                               "Fired server-side on a player's ASC as they travel. EventMagnitude = centimetres accrued since the previous raise.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_EVENT_CURRENCY_SPENT, "GAS.Event.Currency.Spent",
                               "Fired server-side on a player's ASC when currency is charged. EventMagnitude = amount charged.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_EVENT_HARVEST_STRUCK, "GAS.Event.Harvest.Struck",
                               "Fired server-side on the striker's ASC after an accepted harvest swing. EventMagnitude = work units applied; Target = the resource actor; InstigatorTags carry Harvest.Felled when the node fell.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(HARVEST_FELLED, "Harvest.Felled",
                               "Rides in the InstigatorTags of Harvest.Struck when that swing brought the node down");

UE_DEFINE_GAMEPLAY_TAG(GAMEPLAYCUE_ABILITY_HEAL_ACTIVATED, "GameplayCue.Ability.Heal.Activated");
UE_DEFINE_GAMEPLAY_TAG(GAMEPLAYCUE_ABILITY_LEVELUP, "GameplayCue.Ability.LevelUp");

UE_DEFINE_GAMEPLAY_TAG(NOTIFY_ABILITY_ACTIVATION_FAILED_COST, "Notify.Ability.Activation.Failed.Cost");
UE_DEFINE_GAMEPLAY_TAG(NOTIFY_ABILITY_ACTIVATION_FAILED_ISDEAD, "Notify.Ability.Activation.Failed.IsDead");

UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_INPUT_BLOCKED, "GAS.Input.Blocked", "When present on ASC, all ability input is blocked and cleared");

UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_EVENT_PROFICIENCY_GAINED, "GAS.Event.Proficiency.Gained",
                               "Any proficiency track gained XP. The single non-combat hook: fires for gathering, crafting, farming, fishing, hunting, trading and building alike. InstigatorTags carry the track's TrackTag.");
