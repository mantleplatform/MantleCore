// Mantle scripting API for JavaScript/TypeScript. GENERATED from the engine's API registry; do not edit.
// Referenced by tsconfig.json so VS Code type-checks Content/**/Scripts/**/*.ts against this file.
export {};

declare global {

interface Signal<T extends any[] = any[]> {
	connect(handler: (...args: T) => void): Connection;
	/** Fire a custom event from Events.get. */
	fire(...args: T): void;
	once(handler: (...args: T) => void): Connection;
	wait(): Promise<T extends [infer Only] ? Only : T>;
}

class Vector3 {
	constructor(x?: number, y?: number, z?: number);
	readonly x: number;
	readonly y: number;
	readonly z: number;
	readonly magnitude: number;
	readonly unit: Vector3;
	add(other: Vector3 | number): Vector3;
	sub(other: Vector3 | number): Vector3;
	mul(other: Vector3 | number): Vector3;
	div(other: Vector3 | number): Vector3;
	dot(other: Vector3): number;
	cross(other: Vector3): Vector3;
	lerp(goal: Vector3, alpha: number): Vector3;
	distance(other: Vector3): number;
	/** This vector with its part along `normal` removed: flattened onto a surface with that normal, e.g. a velocity slid along a wall or a direction kept level with normal (0, 0, 1). normal need not be unit length; a zero normal gives this vector back. (1.113) */
	projectOnPlane(normal: Vector3): Vector3;
	/** This vector bounced off a surface with the given `normal`: the part along the normal flips, the rest stays. new Vector3(10, 0, -5).reflect(Vector3.zAxis) is (10, 0, 5). normal need not be unit length; a zero normal gives this vector back. (1.113) */
	reflect(normal: Vector3): Vector3;
	/** This vector, shortened to `maxLength` if it is longer; same direction. Errors when maxLength is negative or not a finite number. (1.113) */
	clampMagnitude(maxLength: number): Vector3;
	/** This position moved in a straight line toward `target` by at most `maxStep`, and exactly `target` once within reach: no overshoot. Called each frame with maxStep = speed * dt it moves at a steady speed. Errors when maxStep is negative or not a finite number. (1.113) */
	moveTowards(target: Vector3, maxStep: number): Vector3;
	equals(other: Vector3): boolean;
	toString(): string;
	static readonly zero: Vector3;
	static readonly one: Vector3;
	static readonly xAxis: Vector3;
	static readonly yAxis: Vector3;
	static readonly zAxis: Vector3;
}

/** A thing in the world: any actor in the level. */
interface Entity {
	/** Whether every player's machine follows this entity at any distance, however far the player is (a quest target, a boss). Off by default: a large place sends a player only the entities near them. Set on the server; read on the server and on a client. */
	alwaysRelevant: boolean;
	/** Whether a physics entity is held where it is (true) or simulating (false); the place's physics.simulate says how it starts (a physics object Assets:Spawn makes starts simulating, an Entity:Clone as its original is). Set it on the server to drop or pin it. Every other entity is always anchored, and setting it on one errors. On a client, a physics entity far from the player's views (its prop is not sent there) reads the value it was last seen with here, the place's when it never was. While it is attached (Entity:AttachTo) it reads true and can't be set; Detach gives back what it was. */
	anchored: boolean;
	/** How fast the entity spins, in degrees per second about the world axes (X, Y, Z). Setting it (server only) replaces a physics entity's spin; setting it on an Anchored entity, or one with no physics block, errors. Anything that isn't simulating reads (0, 0, 0). */
	angularVelocity: Vector3;
	/** What AttachTo stuck this entity to, or nil when it isn't attached (or, on a client, the target isn't near enough to be here yet). A player's character reads as the same Entity as Player.Character. Read on the server and on a client. */
	readonly attachedTo: Entity | undefined;
	/** Whether players and objects bump into it. */
	canCollide: boolean;
	/** How many seconds into its clip a SkeletalMesh is now, the same on every screen; nil when it plays no clip, while the clip is still downloading, and always on a dedicated server (it never loads clips). Read-only. Errors when the entity is not a SkeletalMesh. */
	readonly clipTime: number | undefined;
	/** The collision layer the object is on ("Default" until you set it). Set it to the name of a layer made with Collision:CreateLayer, or to "Default" to take it off its layer. Only the objects of your place can be put on a layer, not players, vehicles or NPCs. Server only. (server only) */
	collisionLayer: string;
	/** A mesh's tint as "#RRGGBB", multiplied into its materials; "#FFFFFF" is none. Setting it on the server changes it for everyone, players who join later included; on a client it only changes that client's view. Only materials uploaded with the place can be tinted: errors on an entity with none of those, or that is not a mesh. */
	color: string;
	/** Which dimension this belongs to (see Player.Dimension). A piece of the world (a placed piece, a spawned mesh, a clone, a light) at 0 is seen from every dimension, like the map; a vehicle, an NPC or a physics object at 0 is seen only by players at 0. A person, vehicle or physics object collides only within its dimension; a piece at another dimension is hidden there but still blocks everyone, so place copies apart. Set it right after spawning, in the same frame, and no other dimension ever receives it. Setting a vehicle's dimension takes its riders and its trailer with it. A piece of a level instance follows its copy (set LevelInstance.Dimension; setting it on the piece errors). On a large place, a dimension's script spawns (clones, spawned meshes, lights) reach all its players place-wide; characters, NPCs and vehicles keep their normal distance limits. Whole numbers 0 to 2147483647; errors past 256 dimensions in use at once. Setting it is server only; on a client it reads the piece's dimension, and for a vehicle, NPC or physics object this player's own (a client only has those of its dimension). */
	dimension: number;
	/** False once the entity has been destroyed. */
	readonly exists: boolean;
	/** Whether a World:CreateText text or a UI:CreateWorldPanel panel turns to face each player's camera (upright, turning about the vertical only). Off, it faces the way the entity's Rotation says. Errors on any other entity. Replicates like WorldText. */
	faceCamera: boolean;
	/** Whether a staff's telekinesis or a gravity gun may grab a physics entity (true unless a script sets it false). Set it to false for a prop that must stay where it is; a grab already holding it drops it. An entity with no physics block is never grabbable (false), and setting it on one errors. Set it on the server. On a client, a physics entity far from the player's views (its prop is not sent there) reads the value it was last seen with here, the place's when it never was. */
	grabbable: boolean;
	/** Whether players may pick a physics entity up and hold it in their hand (false unless a script sets it true). It must not be Anchored, and must weigh 50 kg or less. One player holds it at a time; Player.Lifted, Player.Dropped and Player.GrabRefused tell of it with via "hand". Setting it to false makes a hand that holds it let go. Grabbable is apart from it: that one is for the staff, the gravity gun and physics mode. An entity with no physics block is never holdable (false), and setting it on one errors. Set it on the server. On a client, a physics entity far from the player's views reads the value it was last seen with here, false when it never was. */
	holdable: boolean;
	/** Whether this machine holds the entity now: on a client of a large place, true while the entity stands here (scenery built, a clone made, a physics entity's body sent) or is always relevant; on the server and in a standalone game every entity is in range. A physics entity far from the player's views is not in range: a plain stand-in shows where it was last seen, and its Position, Mass, Anchored, Grabbable, Holdable and PhysicsMaterial read what it was last seen with (1.93). */
	readonly inRange: boolean;
	/** The light's color as "#RRGGBB", the same format as Vehicles:SetPaintColor. Replicates like LightEnabled. */
	lightColor: string;
	/** Whether the light shines. Setting it on the server changes it for everyone, players who join later included; on a client it only changes that client's view. Errors if the entity is not a light. */
	lightEnabled: boolean;
	/** A spot light's fully lit cone, in degrees, clamped to 0..90. Errors on other lights. Replicates like LightEnabled. */
	lightInnerCone: number;
	/** How bright the light is, in its own units: a place light keeps the units it was made with, a Lights:Spawn light uses candelas, and a directional light is a sun in sun units (1 is 32,768 lux; 3.5, a clear noon sun, is the default sun), except in an interior place, which has no sun, where it is a lamp in lux. Clamped to 0..100000 (0..200 for a directional light). Replicates like LightEnabled. */
	lightIntensity: number;
	/** "Point", "Spot" or "Directional" when the entity is a light, nil for anything else. Read-only. */
	readonly lightKind: string | undefined;
	/** A spot light's outer cone, where its light fades to nothing, in degrees, clamped to 0..90. Errors on other lights. Replicates like LightEnabled. */
	lightOuterCone: number;
	/** How far a point or spot light reaches, in centimeters, clamped to 1..100000. Errors on a directional light. Replicates like LightEnabled. */
	lightRange: number;
	/** A physics entity's mass in kg: the place's physics.mass, else computed from its collision. 0 for an entity with no physics block. Read-only. On a client, a physics entity far from the player's views (its prop is not sent there) reads the value it was last seen with here, the place's when it never was. */
	readonly mass: number;
	/** The actor's label. */
	readonly name: string;
	/** A physics entity's surface: "default", "rubber" (bouncy), "ice" (slippery), "metal", "wood" or "stone"; the place's physics.material (or Assets:Spawn's PhysicsMaterial) says how it starts. Set it on the server, anchored or not, and every player sees the change. nil for an entity with no physics block, and setting it on one errors, as does any other name. On a client, a physics entity far from the player's views (its prop is not sent there) reads the value it was last seen with here, the place's when it never was. */
	physicsMaterial: string | undefined;
	/** For a piece made by placing mode (a player placing it, or Placing:PlaceAsPlayer), the placer's UserId; nil for any other entity and on a client. Read only, and it survives saves. */
	readonly placedBy: string | undefined;
	/** World location in centimeters. Setting it on the server replicates to everyone; on a client it only changes that client's view. Setting it (or Rotation or Scale) on an entity the place did not mark dynamic is a script error; clones are always dynamic. */
	position: Vector3;
	/** Rotation in degrees as (pitch, yaw, roll). */
	rotation: Vector3;
	/** Scale (1, 1, 1 is normal size). */
	scale: Vector3;
	/** The id of a sound emitter's sound, to pass to Sounds:Play or Sounds:PlayMusic; nil for any other entity. */
	readonly soundId: string | undefined;
	/** Sound emitters only: the emitter's volume, 0 to 2. Setting it from a server script changes it for every player. */
	soundVolume: number;
	/** How see-through a mesh is, from 0 (solid) to 1 (invisible); values outside are clamped. Replicates like Color. Only materials uploaded with the place can be made see-through: errors on an entity with none of those. */
	transparency: number;
	/** How fast the entity moves, in cm/s. Setting it (server only) replaces a physics entity's velocity, and does nothing while it is Anchored; setting it on an entity with no physics block errors. */
	velocity: Vector3;
	/** Whether it is drawn. Hidden entities still collide unless CanCollide is false. */
	visible: boolean;
	/** The UI document a UI:CreateWorldPanel panel shows ("UI/scores.rml"), nil for any other entity. Read-only. */
	readonly worldPanelDocument: string | undefined;
	/** The words a text shows: one World:CreateText made, or a place's Text entity. nil for an entity that is not a text, so a script can ask. Setting it errors on an entity that is not a text, and on more than 512 characters. Set on the server, it changes for every player, players who join later included; on a client it changes only that client's view. */
	worldText: string | undefined;
	/** A text's color as "#RRGGBB", the format Lights use. Errors on an entity that is not a text. Replicates like WorldText. */
	worldTextColor: string;
	/** A text's letter height in cm, clamped to 1..2000. Errors on an entity that is not a text. Replicates like WorldText. */
	worldTextSize: number;
	/** An attribute on this entity changed. */
	readonly attributeChanged: Signal<[name: string, value: any]>;
	/** A clip this side's script started with PlayClip on this SkeletalMesh ended. clipId is the AnimClip it played and reason says how: "completed" (a clip with Loop false played to its end and now holds its last frame), "stopped" (StopClip) or "replaced" (another PlayClip, the same clip replayed included; on a client, also any update from the server to this entity, which puts the server's clip back over the one this client's script played). A looping clip never completes, nor does one at PlayRate 0. Fires once per clip, on the next frame, for the scripts on the side that played it: a server script's clip on the server ("completed" when the clip has played out by the server's clock, the same moment every screen shows it end; a dedicated server reads each clip's length for this), a client script's clip on that client (in single player and on a listen server one machine runs both sides, so every script there hears it). Never fires for the place's own clip, and not once the entity is destroyed. Example: a door that opens and then lets players through: `door:PlayClip("door_open", {Loop = false}) door.ClipEnded:Connect(function(clip, reason) if reason == "completed" then doorway.CanCollide = false end end)`. */
	readonly clipEnded: Signal<[clipId: string, reason: string]>;
	/** A physics entity started touching something (server only): another entity, a player's character, or nil for anything else. Fires once when a contact starts, not while it lasts, and at most a few dozen times a tick across the place. Only physics entities fire it. (server only) */
	readonly collided: Signal<[other: Entity | undefined]>;
	/** Something EntityTouched reported stopped touching this entity (moved away, or was destroyed), 0.15 s after it was last seen touching, or its player changed (see EntityTouched): the same other and player its EntityTouched gave. Never fires once this entity is destroyed: not fired when the zone itself is destroyed. */
	readonly entityTouchEnded: Signal<[other: Entity, player: Player | undefined]>;
	/** Something that can move started touching this entity (overlapping it, or within 4 cm of it; a mover of another dimension than this entity never does, while one at dimension 0 is everyone's: see Entity.Dimension). other is what it was: a vehicle (always as its own Entity, the one Vehicles:Spawn or GetParked hands out; a car no script held yet, such as a place's parked car, becomes a script-held Entity this way, so Vehicles members and signals work on it, without counting towards the cars Vehicles:Spawn may make), with player the player driving it, nil while no player drives it (an NPC driver is not reported); a player's character on foot, with player that player; an NPC (its Entity, the same one NPC:GetEntity() returns), a physics entity, a clone or spawned entity, a placed piece, or a place entity marked "dynamic", each with player nil. Place entities that never move (not dynamic) are never reported. A character or NPC attached to anything (sitting in a vehicle's seat) is skipped: a player in a car comes in with the car, as its driver, and a passenger is not reported. Fires once when the contact starts, and EntityTouchEnded once when it has ended for 0.15 s. When the player changes while it lasts (someone gets into or out of a car that is inside this entity), EntityTouchEnded fires with the old player and EntityTouched again with the new one, in the same frame, so each EntityTouched pairs with one EntityTouchEnded with the same other and player; a player getting out inside it also starts their character's own contact. Touched is unchanged (players on foot only), so a script listening to both hears a player on foot on both. Only an entity a script listens on (EntityTouched or EntityTouchEnded) is checked, once a frame; it needs collision (an entity with CanCollide false, or collision "none", never fires). On a client it sees what that client sees. Example: a checkpoint that counts each player once, on foot or driving: `local passed = {} gate.EntityTouched:Connect(function(other, player) if player and not passed[player] then passed[player] = true print(player.Name, "crossed") end end)`. */
	readonly entityTouched: Signal<[other: Entity, player: Player | undefined]>;
	/** A weapon struck this entity, on the server: a gun's shot (once per pellet), an arrow, spell, round or thrown weapon or shield that struck it directly, a swing of a melee weapon, staff, bow bash or the fists, or a beam (once per damage tick). For targets, crates, switches and cars: anything that is not a player's character or an NPC (those have Player.Damaged and NPC.Damaged). attacker is the player whose weapon it was (nil for an NPC's), toolId the weapon's Tool id, damage what the hit dealt (a gun's after its weak-spot multiplier and distance falloff; the entity itself has no health, so nothing is taken away), position where it struck, and bone the bone or part name the hit named, if any. A blast's splash does not fire it (only what a projectile struck directly), nor a prop flung by the gravity gun or a staff. The entity needs collision the weapon meets: shots, projectiles and beams strike any solid entity; a melee swing strikes only what swings already strike, which today leaves out placed scenery, anchored spawns and physics props. Only an entity a script listens on is checked. Example: `target.Hit:Connect(function(player, _, _, position) if player then score[player] = (score[player] or 0) + 1 end end)`. (server only) (server only) */
	readonly hit: Signal<[attacker: Player | undefined, toolId: string | undefined, damage: number, position: Vector3, bone: string | undefined]>;
	/** A player's character stopped touching this entity. */
	readonly touchEnded: Signal<[player: Player]>;
	/** A player's character started touching this entity (on foot only: a player driving a vehicle fires EntityTouched, with the vehicle and that player). From 1.113 only a player who can see it touches it: an entity at dimension 0 (the shared world) is everyone's, any other only its own dimension's players' (see Entity.Dimension). */
	readonly touched: Signal<[player: Player]>;
	/** Give the entity a tag (fires World:OnTagged handlers). (server only) */
	addTag(tag: string): void;
	/** Spin a physics entity: an angular impulse in kg*cm^2/s about the world axes, in degrees. Does nothing while it is Anchored. Errors on an entity with no physics block. (server only) */
	applyAngularImpulse(impulse: Vector3): void;
	/** Push a physics entity: impulse is in kg*cm/s along the world axes, so its velocity changes by impulse / Mass. Does nothing while it is Anchored. Errors on an entity with no physics block. (server only) */
	applyImpulse(impulse: Vector3): void;
	/** Stick this entity to target so it follows it wherever it goes: a car, a lift or moving platform, an NPC, or a player's character (player.Character). It is sent to players once and then rides by itself, never lagging behind. options.Offset is where it sits in the target's own space (cm, (0, 0, 0) by default: the target's middle, or the bone's), options.Rotation its turn there as (pitch, yaw, roll) degrees, and options.Bone a bone or socket of the target's skeleton ("hand_r", "head", "spine_03") to follow instead of the whole target; Bone = "HeldItem" follows where the player's held tool or gun sits, so a light attached there points where they aim. While a usable item or a consumable is in their hand it follows the palm holding it instead, turned as the item is (Offset and Rotation are then along the item mesh's own axes). Attaching again moves it to the new target or offset. What can be attached: an entity a script may move (a clone, an Assets:Spawn mesh, a light, an effect, a place entity marked "dynamic", a physics entity); a player's character, an NPC or a vehicle can't be (attach things to them instead). A physics entity is held Anchored while attached, and Detach gives it back what Anchored was, so a crate let go off a truck falls. Attached to a player, an NPC, a vehicle or a physics entity it blocks nothing, so it can't push what carries it (overlaps, Touched and raycasts still find it); attached to anything else it keeps its collision, so a floor riding a lift still holds players up. If the target goes (destroyed, or a player's character replaced when they respawn or leave), the attachment ends and the entity stays where it was. Setting its Position or Rotation, or tweening either, detaches it first. On a player's character Offset may be at most 50 cm and the entity at most 2 m across; anywhere else Offset may be up to 100 m. A place holds at most 256 attachments. Errors for an unknown Bone, a target that rides this entity, or past these limits. On the server everyone sees it; on a client only that player does (a physics entity is attached by a server script only). An attached entity can't be cloned. Example, a flashlight: `local light = Lights:Spawn("Spot", Vector3.new(0, 0, 0)) light:AttachTo(player.Character, {Bone = "HeldItem", Offset = Vector3.new(0, 20, 0)})`. */
	attachTo(target: Entity, options?: { offset?: Vector3 | undefined; rotation?: Vector3 | undefined; bone?: string | undefined }): void;
	/** Remove the outline SetHighlight drew around this entity. On the server it goes for everyone; on a client it removes only that client's own highlight (the server's, if any, shows again). Does nothing when it has none. */
	clearHighlight(): void;
	/** Make a copy (same look, tags and place). On the server the copy appears for everyone; on a client only for that player. Tip: keep a hidden template and clone it. A physics entity is copied by a server script: the copy has its mass, PhysicsMaterial, Grabbable, Holdable and hold grip, starts Anchored or simulating as the original is, at rest, and can be joined with Constraints:Create. It stands exactly where the original does until you move it, and physics only steps after your script, so set its Position right after cloning. A Constraint or an NPC can't be cloned (it errors, and says how to make another), nor can a client script clone a physics entity, and an entity attached with AttachTo can't be cloned until it is detached. */
	clone(): Entity;
	/** Remove the entity. On the server it disappears for everyone; on a client only for that player. */
	destroy(): void;
	/** Let go of what AttachTo stuck this entity to. It stays where it is now, with its own collision back, and a physics entity Anchored as it was before (so it falls if it simulated). Does nothing when it isn't attached. On a client it changes only that player's view. */
	detach(): void;
	/** A custom value stored on the entity, or nil. */
	getAttribute(name: string): any;
	/** The material asset id a mesh shows in a slot (0 when left out), or nil when the slot shows the mesh's own material. */
	getMaterial(slot?: number | undefined): string | undefined;
	/** Scatters only: a number as 16 hex digits that summarizes every instance this Scatter generates (its whole stream, in its own space), so two machines' values can be compared. For a Scatter of more than 200000 instances the first call reads every cell, which takes a moment on a big one, counts against the script's time (reading it again within a second can stop the script for using too much), and can be made 4 times a second at most. Errors when the entity is not a Scatter. */
	getScatterHash(): string;
	/** All of the entity's tags. */
	getTags(): (string)[];
	/** Whether the entity has this tag. */
	hasTag(tag: string): boolean;
	/** Scatters only: the instances this Scatter generates inside the world-space box from `min` to `max` (x and y; z is ignored), as a list of {Position: Vector3, Rotation: Vector3 (pitch, yaw, roll degrees), Scale: number, Mesh: string}. It is the Scatter's whole stream, the same on the server and every client, whether or not any is in range or drawn (a client draws fewer on a low Foliage setting, and one of more than 200000 instances is drawn only around each player). The box is at most 200 m by 200 m and holds at most 2000 instances, and a script may call it 10 times a second; past any of these the call fails with a message. Errors when the entity is not a Scatter. */
	instancesIn(min: Vector3, max: Vector3): ({ position: Vector3; rotation: Vector3; scale: number; mesh: string })[];
	/** Whether this entity is seen by that player: it is in their dimension (a piece at dimension 0 is in every one) and not hidden for them with SetVisibleFor. Its own Visible is not counted. (server only) */
	isVisibleFor(player: Player): boolean;
	/** Call handler with the attribute's value now and every time it changes. */
	observeAttribute(name: string, handler: (value: any) => void): Connection;
	/** Play one of the place's AnimClip assets on a SkeletalMesh, starting now. Leave clipAssetId out (or nil) to restart the clip it plays now, or its own. params: Loop (true by default; false holds the last frame), PlayRate (clip seconds per second, 1 by default, clamped to 0..10) and StartOffset (seconds into the clip to start at, 0 by default, clamped to 0..3600). On the server it plays for everyone, players who join later included, in step on every screen; on a client it only changes that client's view. Errors when the entity is not a SkeletalMesh, the id is not an AnimClip in the place's assets, or the clip was authored on another skeleton (on a dedicated server, which never loads clips, that last one shows on each player's screen as the mesh's resting pose instead). */
	playClip(clipAssetId?: string | undefined, params?: { loop?: boolean | undefined; playRate?: number | undefined; startOffset?: number | undefined } | undefined): void;
	/** Effects only: start emitting. A looping effect already playing keeps going; one that does not loop bursts for a second again. On the server it plays for everyone, players who join later included; on a client it only changes that client's view. Errors when the entity is not an Effect. */
	playEffect(): void;
	/** Sound emitters only: play the emitter's sound again from the beginning (looping if the emitter loops). From a server script every player hears it. */
	playSound(): void;
	/** Remove a tag (fires World:OnUntagged handlers). (server only) */
	removeTag(tag: string): void;
	/** Store a custom value on the entity (numbers, strings, booleans, Vector3, tables). Server values replicate. */
	setAttribute(name: string, value: any): void;
	/** Effects only: tint the particles, "#RRGGBB"; the next particles take it. Replicates like PlayEffect. Errors when the entity is not an Effect or the color is not "#RRGGBB". */
	setEffectColor(color: string): void;
	/** Effects only: how many particles spawn a second, clamped to 0..200; 0 emits nothing while it still plays. Replicates like PlayEffect. Errors when the entity is not an Effect. */
	setEffectRate(rate: number): void;
	/** Draw an outline around this entity, the same outline Mantle draws around what a player can interact with: for loot and pickups, quest targets, teammates seen through walls, or a hint that something can be used. Works on any entity with a look, a player's character (player.Character) and an NPC (npc:GetEntity()) included. options.Color is "#RRGGBB" (the interaction outline's gold by default), options.Thickness the line's width in screen pixels, 0.5 to 6 (1.5 by default; outside that it is clamped), and options.ThroughWalls (false by default) draws the line even where walls or other things stand in front of the entity. Calling it again changes the look. On the server everyone sees it, players who join later included; on a client only that player does, and a client's highlight shows over the server's on the same entity until the client clears it. While highlighted, an entity the player can interact with keeps this look instead of the interaction outline, which comes back when the highlight is cleared. A highlight on a character, NPC or vehicle ends when it is gone (a player's character is replaced when they respawn: highlight the new one in Player.CharacterAdded); one on any entity ends when it is destroyed. Up to 256 entities can be highlighted at once on the server, and 256 by each client; up to 15 different looks show at once on a screen (more share the nearest colour). A highlight shows on the next frame or so, not mid-script. A mesh that already draws into the outline buffer for another effect keeps that effect and is not outlined. Errors when the color is not "#RRGGBB", for an unknown option, or past 256. Example: `chest:SetHighlight({Color = "#33FF66", ThroughWalls = true})`. */
	setHighlight(options?: { color?: string | undefined; thickness?: number | undefined; throughWalls?: boolean | undefined }): void;
	/** Say where a hand holds a Holdable physics entity: a hammer by its handle. position is the palm's place in cm along the entity's own axes, before its Scale. rotation is the hand's turn against the entity, in degrees as (pitch, yaw, roll): the hand's forward is the way the fist points, its up the way the thumb is up; left out, the two are lined up. With no position the entity is held where the hand took it, as it is without this call. Heard at the next take. Errors on an entity with no physics block. (server only) */
	setHoldGrip(position?: Vector3 | undefined, rotation?: Vector3 | undefined): void;
	/** Show another of the place's Material assets on this mesh: in one material slot (counting from 0), or in every slot when slot is left out. "" puts the place's own material back. Replicates like Color. Errors when the id is not a Material in the place's assets, the slot doesn't exist, or the entity is not a mesh. */
	setMaterial(assetId: string, slot?: number | undefined): void;
	/** Scatters only (server): change the keys of the table you give; every other setting stays. The keys are the Scatter place-file keys (seed, halfExtent, density, scale, alignment (upright, tilted, tumbled or ground), maxTilt, meshes, drawDistance, placement, maxSlopeDegrees, minSlopeDegrees, minHeight, maxHeight, paintLayer, minLayerWeight, maxLayerWeight, shape, radius, path, width, pathStep, exclusions, pathExclusions, minSpacing, clusterCount, clusterRadius, collision), checked with the same limits and messages as publishing a place, the place-wide caps included (2000000 instances, 2000 colliding; more than 200000 needs a drawDistance): a value that is refused is an error and the Scatter keeps its settings. Every player generates the new instances on their own machine, so nothing but the settings is sent; a Scatter can change at most 4 times a second. Errors when the entity is not a Scatter. (server only) */
	setScatterSettings(settings: Record<string, any>): void;
	/** Hide (false) or show again (true) this entity for one player only. Everyone else is unchanged, and so is the player's own dimension: this can't show something from another dimension (it is seen only when it is in the player's dimension AND not hidden for them). A vehicle, NPC or physics object is not sent to that player at all, with what it carries (its riders, a trailer, a held tool); a player inside a vehicle hidden for them still gets it while they ride. A piece (a placed piece, a clone, a spawned mesh or light) is hidden on their screen and still blocks them if it blocks. Lasts until the player leaves or the entity is destroyed. Errors past 1024 hidden vehicles, NPCs and physics objects at once, past 1024 pieces hidden for one player, or when the server can't keep it apart, changing nothing. Example: coin:SetVisibleFor(player, false) once they picked it up -- everyone else still sees it. (server only) */
	setVisibleFor(player: Player, visible: boolean): void;
	/** Set one of a world panel's document data values, as UiDocument:SetData does ({{key}} in the document); nil removes it. Called on the server, every player's screen updates, players who join later included; on a client only that client's does. A panel's data together is at most 4 KB. Errors on an entity that is not a world panel, a bad key or a value a document can't take (a function). Example: board:SetWorldPanelData("leader", "Sam") */
	setWorldPanelData(key: string, value: any): void;
	/** Stop a SkeletalMesh's clip: it shows its resting pose until the next PlayClip. Replicates like PlayClip. Errors when the entity is not a SkeletalMesh. */
	stopClip(): void;
	/** Effects only: stop emitting; the particles already out die out. Replicates like PlayEffect. Errors when the entity is not an Effect. */
	stopEffect(): void;
	/** Sound emitters only: stop the emitter's sound, fading it out over fadeOut seconds (0 by default). It stays silent until PlaySound, from a server script for players who join later too. */
	stopSound(fadeOut?: number | undefined): void;
	/** Smoothly move/rotate/scale to the goal. Since script API 1.8 the goal can also fade a light's LightColor or LightIntensity, or a mesh's Color; those errors like setting them would. style: Linear, Sine, Quad, Cubic, Quart, Quint, Exponential, Circular, Back, Bounce, Elastic. direction: In, Out, InOut. Returns a Completed signal. A Position, Rotation or Scale goal on an entity the place did not mark dynamic is a script error, like setting them. */
	tween(goal: { position?: Vector3 | undefined; rotation?: Vector3 | undefined; scale?: Vector3 | undefined; lightColor?: string | undefined; lightIntensity?: number | undefined; color?: string | undefined }, seconds: number, style?: string | undefined, direction?: string | undefined): Signal;
}

/** A connected player. */
interface Player {
	/** Whether Mantle may help this player aim, on devices where it does and the player left it on. true unless a script turns it off, for example in a ranked match. It never gives help to a player who has none. Setting it (server only) lasts for the rest of the session, through respawns, until the script that set it stops, when it is on again. Readable on the server and on that player's own client. */
	aimHelpEnabled: boolean;
	/** How much of every hit the character shrugs off, as a percent from 0 (none, the default) to 100 (all of it). Armor works before the Shield and health. nil while the player has no character. Setting it (server only) clamps to 0..100 and lasts for the rest of the session, through respawns. */
	armor: number | undefined;
	/** The item id of the avatar (body) the player has on, or nil before their look has arrived. Read-only. (server only) */
	readonly avatar: string | undefined;
	/** The seconds of air the character has left, from 0 to MaxBreath (it counts in small steps, the same on every machine, and moves only while BreathEnabled is true); nil while the player has no character. Setting it (server only) clamps to 0..MaxBreath and restarts the wait before it refills. Every new character starts full. */
	breath: number | undefined;
	/** Whether the player can run out of air underwater (false unless a script turns it on, so swimming is free in places that never use it); nil while the player has no character. With it on, Breath drains one second a second while IsUnderwater, refills at the surface after BreathRegenDelay, and once it is gone the character takes DrownDamage every second until it surfaces or dies (Died then says "Drown"). Turning it on starts the breath full. Setting it (server only) lasts for the rest of the session, through respawns. */
	breathEnabled: boolean | undefined;
	/** How many seconds of breath come back each second at the surface (10 unless a script changes it); nil while the player has no character. Setting it (server only) clamps to 0..10000 and lasts for the rest of the session. */
	breathRegen: number | undefined;
	/** How many seconds after the head comes out of the water before breath starts coming back (0.5 unless a script changes it); nil while the player has no character. Setting it (server only) clamps to 0..60 and lasts for the rest of the session. */
	breathRegenDelay: number | undefined;
	/** The player's body in the world, or nil while respawning. */
	readonly character: Entity | undefined;
	/** Whether the player can vault, mantle and climb (true unless a script changes it); nil while the player has no character. Setting it (server only) to false makes the jump key only jump at a wall or ledge, and ends a vault or climb under way. Use it for obbies and parkour courses that must be walked the intended way. It lasts for the rest of the session, through respawns. */
	climbEnabled: boolean | undefined;
	/** Whether this player has Mantle's built-in combat moves: fists that punch and guard, and dodge and roll. false unless the place turns it on (settings.combat in the place file) or a script does. A weapon a script or a pickup gives the player works either way. Setting it (server only) lasts for the rest of the session, through respawns, until the script that set it stops, when the player goes back to the place's setting. DodgeEnabled stays a finer switch while this is on. Readable on the server and on that player's own client. */
	combatEnabled: boolean;
	/** Whether the player can crouch or slide (true unless a script changes it); nil while the player has no character. Setting it (server only) to false stands a crouching player up and the crouch key does nothing until it is true again. It lasts for the rest of the session, through respawns. */
	crouchEnabled: boolean | undefined;
	/** How fast the character moves while crouched, in centimeters per second (165 unless a script changes it; it scales with WalkSpeed until you set it). nil while the player has no character. Setting it (server only) clamps to 0..1500 and lasts for the rest of the session, through respawns. */
	crouchSpeed: number | undefined;
	/** Which dimension this player is in: 0 (the shared world) by default. A player sees, hears and touches only the players, NPCs, vehicles, physics objects and world items in the same dimension, plus the world's pieces at 0 and the pieces set to this dimension. Putting a player in another dimension cuts them off from everyone else entirely: players in different dimensions never hear each other, and that includes Voice audiences a script set (SetAudience, a radio or a phone). Your own Voice rules still apply on top, so a script can mute more within a dimension but never un-mute across dimensions. Pieces of another dimension are hidden but still block, so put different rooms in different places (the same shell at the same spot is fine). Kept through respawn; a player who leaves and joins again starts at 0. Setting it while seated takes the player out of the seat first (move the vehicle with Entity.Dimension to take its riders along). Whole numbers 0 to 2147483647. Errors past 256 dimensions in use at once, or when the server can't keep one more dimension apart, changing nothing. Readable on every client; setting it is server only. Example: player.Dimension = 1000 + n puts a player in a room of their own. */
	dimension: number;
	/** Whether the player can dodge and roll (true unless a script changes it); nil while the player has no character. Setting it (server only) to false makes the dodge key (Left Alt, gamepad B tap) do nothing; a dodge already under way plays out. It lasts for the rest of the session, through respawns. */
	dodgeEnabled: boolean | undefined;
	/** Whether the player gets one more jump in the air (false unless a script changes it); nil while the player has no character. The extra jump comes back when they land. It works in any play style, and out of one. Setting it (server only) lasts for the rest of the session, through respawns. The server checks the jump, and jump height still comes from JumpHeight. */
	doubleJump: boolean | undefined;
	/** How much health a character out of breath loses each second, dealt once a second and tagged "Drown" (10 unless a script changes it). It goes past Armor and Shield, and nobody is credited for the kill. 0 lets a character stay under forever once its breath is gone. nil while the player has no character. Setting it (server only) clamps to 0..10000 and lasts for the rest of the session. Only counts while BreathEnabled is true. */
	drownDamage: number | undefined;
	/**
	 * How much health a hard landing costs: this much for every 100 centimeters per second the character hits the ground faster than FallDamageSpeed. 0 (the default) means falls never hurt. The hit is dealt like any other, tagged "Fall" with no attacker: Armor and Shield take their share, Players:OnDamaging can change or block it, and Damaged and Died say "Fall". Falling into water deep enough to swim in never hurts (there is no landing); shallow water does. A Teleport keeps the speed of a fall, but only the speed gained after it counts. A Launch is a fall like any other: a jump pad that throws high hurts on the way down unless FallDamageSpeed is raised. nil while the player has no character. Setting it (server only) clamps to 0..10000 and lasts for the rest of the session, through respawns.
	 * Example: player.FallDamage = 5 -- a landing at 1700 cm/s costs (1700 - 1200) / 100 * 5 = 25 health
	 */
	fallDamage: number | undefined;
	/** The landing speed in centimeters per second from which a fall starts to hurt (1200 unless a script changes it: a drop of about 7 meters at normal gravity). Only counts while FallDamage is above 0. Landed's fallSpeed is the same measure. nil while the player has no character. Setting it (server only) clamps to 0..100000 and lasts for the rest of the session, through respawns. */
	fallDamageSpeed: number | undefined;
	/** How many seconds this player holds the attack to charge a punch fully: the place's settings.fists chargeSeconds (1 unless the place says) until a script sets it. nil while the player has no character. Setting it (server only) clamps to 0.1..10 and lasts for the rest of the session, through respawns. */
	fistChargeSeconds: number | undefined;
	/**
	 * How much health a plain punch of this player's bare hands costs: the place's settings.fists damage (20 unless the place says) until a script sets it. nil while the player has no character. Setting it (server only) clamps to 0..1000 and lasts for the rest of the session, through respawns. The fists punch only while CombatEnabled and ToolsEnabled are true. Knuckle weapons keep their own numbers.
	 * Example: player.FistDamage = 45 -- a boxer hits harder than everyone else
	 */
	fistDamage: number | undefined;
	/** How many times FistDamage a fully charged punch does (hold the attack, then let go): the place's settings.fists heavyMultiplier (2 unless the place says) until a script sets it. nil while the player has no character. Setting it (server only) clamps to 1..10 and lasts for the rest of the session, through respawns. */
	fistHeavyMultiplier: number | undefined;
	/** How far this player's punches hit, in centimeters: the place's settings.fists reach (100 unless the place says) until a script sets it. nil while the player has no character. Setting it (server only) clamps to 30..1000 and lasts for the rest of the session, through respawns. The arms do not stretch: a long reach hits what the punch points at. */
	fistReach: number | undefined;
	/** The gait mode a script gave the player: "Auto" (the default), "Walk", "Jog" or "Sprint"; nil while the player has no character. It is a toggle mode: once set, the character moves in that gait until it is changed, with the same speed, pose and animations, swimming stroke, Stamina use and Player.SprintStarted / SprintStopped events as when the matching key is used, and for every way of moving, ClickToMove of the top-down play style included. "Auto" leaves the gait to the player's keys as always (the walk toggle, how far the stick is pushed, the sprint key). "Walk" and "Jog" are the gait the character moves in with no key held: the walk toggle and the stick's depth stop mattering, and the player's sprint key still sprints on top, so set SprintEnabled to false to hold them to it. "Sprint" sprints whenever the character moves forward, whatever the keys do, and the character jogs while it cannot (moving backwards or sideways, SprintEnabled false, out of Stamina). A crouched or sliding character is never sprinting, and it takes the mode up again when it stands. WalkSpeed and SprintSpeed set how fast each gait is. Setting it (server only) takes the names in any capitals, fails on any other, and lasts for the rest of the session, through respawns. */
	gait: string | undefined;
	/** Whether the player's gravity gun works (true unless a script changes it); nil while the player has no character. A gun whose weapon has a gravity block grabs the physics prop under the crosshair with left mouse and launches it with the next click. Setting it (server only) to false makes the gun do nothing, and drops what it holds. A staff's telekinesis keeps StaffExtraEnabled. It lasts for the rest of the session, through respawns. */
	grabEnabled: boolean | undefined;
	/** How strongly gravity pulls this player, as a multiple of the place's gravity (World.Gravity): 1 unless a script changes it, 0.25 falls a quarter as hard, 0 floats. nil while the player has no character. Jumps go higher under lower gravity; a JumpHeight a script set stays that height (the jump is slower instead), except with no gravity at all, where a jump leaves at the normal speed and keeps floating up. Setting it (server only) clamps to 0..10 and lasts for the rest of the session, through respawns. The player's own machine predicts with the same value, so moving stays smooth. */
	gravityScale: number | undefined;
	/** The character's health, from 0 to MaxHealth; nil while the player has no character. Weapons and TakeDamage lower this same value. Setting it (server only) clamps to 0..MaxHealth, and 0 kills the character with no killer. Setting it on a dead player, or one driving a vehicle, does nothing: use Respawn to bring a player back. While HealthEnabled is false, setting it to 0 does nothing and prints a warning to the script output. */
	health: number | undefined;
	/** Whether this player has health: damage, death, and falling out of the map killing them. false unless the place turns it on (settings.health in the place file) or a script does. Setting it (server only) lasts for the rest of the session, through respawns, until the script that set it stops, when the player goes back to the place's setting. Armor and Shield only matter while it is on. While it is off nothing hurts the player (weapons, vehicles, crashes, drowning and TakeDamage do nothing), Kill and setting Health to 0 do nothing and print a warning to the script output, and falling out of the map moves the player to a spawn point with no death. Turning it on mid-game starts the player at full health. Readable on the server and on that player's own client. */
	healthEnabled: boolean;
	/** The id of the Tool in the player's hands (the id Backpack:GetTools lists); nil with bare hands, and while the player has no character. Readable on the server and on every client. */
	readonly heldToolId: string | undefined;
	/** How full the character's hunger pool is, from 0 (empty: it hurts) to MaxHunger (it counts in small steps, and moves only while HungerEnabled is true). nil while the player has no character, and on any machine but the server and the player's own. Setting it (server only) clamps to 0..MaxHunger: that is how a script feeds the player. Every new character starts full. */
	hunger: number | undefined;
	/** How much health the character loses each second while its Hunger is empty, dealt once a second and tagged "Hunger" (1 unless a script changes it). It goes past Armor and Shield, and nobody is credited for the kill. 0: an empty pool does no harm. nil while the player has no character, and on any machine but the server and the player's own. Setting it (server only) clamps to 0..10000 and lasts for the rest of the session, through respawns. */
	hungerDamage: number | undefined;
	/** How much Hunger the character loses each second while HungerEnabled is true (0.1 unless a script changes it: a full pool of 100 lasts about 17 minutes). 0 holds it where it is. nil while the player has no character, and on any machine but the server and the player's own. Setting it (server only) clamps to 0..10000 and lasts for the rest of the session, through respawns. */
	hungerDrain: number | undefined;
	/** Whether the player gets hungry (false unless a script turns it on, so places that never use it play as before). With it on, Hunger drains by HungerDrain every second, and once it is empty the character takes HungerDamage every second until something fills it again (Died then says "Hunger"): a script setting Hunger, or a consumable whose effect is hunger. Turning it on starts it full. nil while the player has no character, and on any machine but the server and the player's own. Setting it (server only) lasts for the rest of the session, through respawns. Mantle draws no bar for it: show it with your own UI. */
	hungerEnabled: boolean | undefined;
	/** What the player is playing with now: "Keyboard" (with a mouse), "Gamepad", "Touch" or "Headset". It is what they used last, so it changes when they pick up a pad; InputDeviceChanged tells you. Read-only. Readable on the server for every player and on that player's own client; nil on another player's client, and on the server for the moment before the player's machine has said. The player's own machine says it, so a cheater can lie: use it to choose what to show, never to decide who wins, who is allowed something or what a hit does. Example: if player.InputDevice == "Gamepad" then hint.Text = "Use the left stick" end */
	readonly inputDevice: string | undefined;
	/** Whether the player's own controls move and act for their character (true unless a script changes it); nil while the player has no character. Setting it (server only) to false stops moving, looking around, aiming, jumping, crouching, dodging, climbing, using tools and entering or driving vehicles: the keys and the pad do nothing for the character, and a key held at the time is let go. The menu (Esc, Start), chat, push to talk, the leaderboard and script UI still work, and so do the place's own Input bindings, so a cutscene can still be skipped with a key. Scripts can still move the character (Teleport, Launch; Player:Jump is refused while it is false). A player driving a vehicle can neither drive nor get out while it is false: the controls go to rest. Turning it off (or on) mid-move can cost the player's own machine one round trip of corrected movement, as ToolsEnabled does. It lasts for the rest of the session, through respawns. Use it for cutscenes, stuns and freezes, and intro sequences. */
	inputEnabled: boolean | undefined;
	/** Whether the character is crouched right now (by the key, a slide or ForceCrouch). nil while the player has no character. Read-only. */
	readonly isCrouched: boolean | undefined;
	/** Whether the character is standing on the ground right now (walking, running or crouched; not in the air, swimming, climbing or seated). nil while the player has no character. Read-only, on the server and every client. */
	readonly isGrounded: boolean | undefined;
	/** Whether the character is limp on the ground right now: from Ragdoll, or a hard hit, a blast or being thrown off a vehicle knocked it down. nil while the player has no character. Read-only. */
	readonly isRagdolled: boolean | undefined;
	/** Whether the character is sprinting right now: sprinting because the sprint key is held or because Gait is "Sprint", and moving forward fast enough. nil while the player has no character. Read-only. */
	readonly isSprinting: boolean | undefined;
	/** Whether the character is swimming in water right now (wading in the shallows is not swimming). nil while the player has no character. Read-only. */
	readonly isSwimming: boolean | undefined;
	/** Whether the character is swimming with its head under the surface right now: the test breath uses. nil while the player has no character. Read-only. */
	readonly isUnderwater: boolean | undefined;
	/** How high the character's jump rises, in centimeters (about 90 under normal gravity unless a script changes it). nil while the player has no character. Setting it (server only) clamps to 0..1000 and lasts for the rest of the session, through respawns; 0 stops ordinary jumps. */
	jumpHeight: number | undefined;
	/** How much stamina a jump costs (0 unless a script changes it, so jumping is free); with a cost, a character with less stamina than that cannot jump. nil while the player has no character. Setting it (server only) clamps to 0..10000 and lasts for the rest of the session. Only counts while StaminaEnabled is true. */
	jumpStaminaCost: number | undefined;
	/** How many seconds the character can stay underwater on a full breath (20 unless a script changes it); nil while the player has no character. Setting it (server only) clamps to 1..3600 and lasts for the rest of the session, through respawns. Lowering it below Breath lowers Breath too; raising it does not refill. */
	maxBreath: number | undefined;
	/** The most health the character can have (100 unless a script changes it); nil while the player has no character. Setting it (server only) clamps to 1..10000 and lasts for the rest of the session: every respawn starts with full health at this maximum. Lowering it below Health lowers Health too; raising it does not heal. */
	maxHealth: number | undefined;
	/** The full hunger pool (100 unless a script changes it). nil while the player has no character, and on any machine but the server and the player's own. Setting it (server only) clamps to 1..10000 and lasts for the rest of the session, through respawns. Lowering it below Hunger lowers Hunger too; raising it keeps a full pool full. */
	maxHunger: number | undefined;
	/** The size of the shield pool (0, no shield, unless a script changes it); nil while the player has no character. Setting it (server only) clamps to 0..10000 and lasts for the rest of the session. A shield above the new size drops to it; raising an existing shield does not fill the pool (set Shield for that), but giving a shield to a player who had none starts it full. */
	maxShield: number | undefined;
	/** The most stamina the character can have (100 unless a script changes it); nil while the player has no character. Setting it (server only) clamps to 1..10000 and lasts for the rest of the session, through respawns. Lowering it below Stamina lowers Stamina too; raising it does not refill. */
	maxStamina: number | undefined;
	/** The full thirst pool (100 unless a script changes it). nil while the player has no character, and on any machine but the server and the player's own. Setting it (server only) clamps to 1..10000 and lasts for the rest of the session, through respawns. Lowering it below Thirst lowers Thirst too; raising it keeps a full pool full. */
	maxThirst: number | undefined;
	/** The player's Epic display name. */
	readonly name: string;
	/** The player's round-trip time to the server in milliseconds, a whole number. Read-only. Works on the server and every client, for any player. It is the average of the last few seconds, updated about once a second; on another player's client it arrives with that player's replication, in 4 ms steps and at most 1020 (about 1100 elsewhere). 0 when there is no network in between (single player, a listen server's own player) or before the first measurement, and when the player has left. Example: label.Text = player.Ping .. " ms" */
	readonly ping: number;
	/** The name, in the place's avatarStorage, of the Custom avatar the player is right now (put on with SetAvatar), or nil when they are their own avatar. Read-only. Readable on the server and on every client. */
	readonly placeAvatar: string | undefined;
	/** The play style this player has now, "Default", "TopDown" or "SideScroll", whether it came from the place's settings.playStyle or a script's SetPlayStyle. Read-only. Readable on the server and on that player's own client. */
	readonly playStyle: string;
	/** The options in effect for this player's play style, with defaults filled in, or nil for "Default", which has none. Read-only. Readable on the server and on that player's own client. TopDown fills MinDistance to HideWalls; SideScroll fills Path (when you gave none, the two points of the line through the character, 1 km apart, with Z 0), Height and LookAhead, and Bounds only when set. */
	readonly playStyleOptions: { distance: number; minDistance?: number | undefined; maxDistance?: number | undefined; pitch?: number | undefined; yaw?: number | undefined; fieldOfView: number; clickToMove?: boolean | undefined; hideWalls?: boolean | undefined; path?: (Vector3)[] | undefined; height?: number | undefined; lookAhead?: number | undefined; bounds?: { min: number; max: number } | undefined } | undefined;
	/** Where the player's character is. */
	readonly position: Vector3 | undefined;
	/** Seconds the character must go without being hurt before health and shield start coming back (5 unless a script changes it); nil while the player has no character. Setting it (server only) clamps to 0..60 and lasts for the rest of the session. */
	regenDelay: number | undefined;
	/** Health the character gets back per second once RegenDelay seconds have passed since it was last hurt (0, no regeneration, unless a script changes it); nil while the player has no character. Setting it (server only) clamps to 0..1000 and lasts for the rest of the session. */
	regenRate: number | undefined;
	/** The finger the player's ring (the "acc_ring" slot) is on: "thumb_l", "index_l", "middle_l", "ring_l", "pinky_l", "thumb_r", "index_r", "middle_r", "ring_r" or "pinky_r"; nil when no ring is worn or their look has not arrived. Read-only. (server only) */
	readonly ringFinger: string | undefined;
	/** The character's shield: a pool that soaks up damage (after Armor) before health is touched. 0 to MaxShield; nil while the player has no character. Setting it (server only) changes the pool now and clamps to 0..MaxShield; every respawn starts with it full. */
	shield: number | undefined;
	/** Shield the character gets back per second after the same RegenDelay (0, none, unless a script changes it); nil while the player has no character. Setting it (server only) clamps to 0..1000 and lasts for the rest of the session. */
	shieldRegenRate: number | undefined;
	/** Whether the player can sprint (true unless a script changes it); nil while the player has no character. Setting it (server only) to false stops a sprint at once and the sprint key does nothing until it is true again. It lasts for the rest of the session, through respawns. */
	sprintEnabled: boolean | undefined;
	/** How fast the character sprints, in centimeters per second (585 unless a script changes it; it scales with WalkSpeed until you set it). nil while the player has no character. Setting it (server only) clamps to 0..1500 and lasts for the rest of the session, through respawns. */
	sprintSpeed: number | undefined;
	/** Whether the player's staff extra works (true unless a script changes it); nil while the player has no character. A staff whose weapon names an extra (telekinesis, blink, heal, dash or levitate) uses it on Q (gamepad D-pad up). Setting it (server only) to false makes Q do nothing, and ends an extra under way: a held prop or player is dropped, a float ends and the body falls, a dash ends, a blink or heal is canceled. Use it for a safe zone or a cutscene. It lasts for the rest of the session, through respawns. */
	staffExtraEnabled: boolean | undefined;
	/** The stamina the character has left, from 0 to MaxStamina (it counts in small steps, the same on every machine, and moves only while StaminaEnabled is true); nil while the player has no character. Setting it (server only) clamps to 0..MaxStamina. Every new character starts full. */
	stamina: number | undefined;
	/** How much stamina sprinting uses each second (20 unless a script changes it); nil while the player has no character. Setting it (server only) clamps to 0..10000 and lasts for the rest of the session. */
	staminaDrain: number | undefined;
	/** Whether the player has a stamina pool (false unless a script turns it on, so places that never use it play as before); nil while the player has no character. With it on, sprinting drains Stamina, Stamina refills after a short rest, a sprint stops at zero and cannot restart until a tenth of MaxStamina has come back, and jumping can cost JumpStaminaCost. Turning it on starts the pool full. Setting it (server only) lasts for the rest of the session, through respawns. */
	staminaEnabled: boolean | undefined;
	/** How much stamina comes back each second once the character has rested (15 unless a script changes it); nil while the player has no character. Setting it (server only) clamps to 0..10000 and lasts for the rest of the session. */
	staminaRegen: number | undefined;
	/** How many seconds after sprinting (or a jump that cost stamina) before stamina starts coming back (1 unless a script changes it); nil while the player has no character. Setting it (server only) clamps to 0..60 and lasts for the rest of the session. */
	staminaRegenDelay: number | undefined;
	/** The name of the team the player is on, or nil for none. Setting it (server only) puts the player on that team, which must exist (Teams:Create); set nil to take them off. Fires Teams.PlayerTeamChanged. Team membership replicates, so client scripts can read it, and it lasts while the player is in the session. */
	team: string | undefined;
	/** How full the character's thirst pool is, from 0 (empty: it hurts) to MaxThirst (it counts in small steps, and moves only while ThirstEnabled is true). nil while the player has no character, and on any machine but the server and the player's own. Setting it (server only) clamps to 0..MaxThirst: that is how a script feeds the player. Every new character starts full. */
	thirst: number | undefined;
	/** How much health the character loses each second while its Thirst is empty, dealt once a second and tagged "Thirst" (1 unless a script changes it). It goes past Armor and Shield, and nobody is credited for the kill. 0: an empty pool does no harm. nil while the player has no character, and on any machine but the server and the player's own. Setting it (server only) clamps to 0..10000 and lasts for the rest of the session, through respawns. */
	thirstDamage: number | undefined;
	/** How much Thirst the character loses each second while ThirstEnabled is true (0.1 unless a script changes it: a full pool of 100 lasts about 17 minutes). 0 holds it where it is. nil while the player has no character, and on any machine but the server and the player's own. Setting it (server only) clamps to 0..10000 and lasts for the rest of the session, through respawns. */
	thirstDrain: number | undefined;
	/** Whether the player gets thirsty (false unless a script turns it on, so places that never use it play as before). With it on, Thirst drains by ThirstDrain every second, and once it is empty the character takes ThirstDamage every second until something fills it again (Died then says "Thirst"): a script setting Thirst, or a consumable whose effect is thirst. Turning it on starts it full. nil while the player has no character, and on any machine but the server and the player's own. Setting it (server only) lasts for the rest of the session, through respawns. Mantle draws no bar for it: show it with your own UI. */
	thirstEnabled: boolean | undefined;
	/** Whether the player can use their tools (true unless a script changes it); nil while the player has no character. Setting it (server only) to false puts the tool in hand away and leaves the hands empty: no attacking, guarding, firing, reloading, using an item, drawing a tool or switching tools, the built-in fists included. The tools stay in the Backpack, and a tool a script or pickup gives meanwhile goes into the Backpack without coming to hand. Setting it back to true gives back the tool it put away (if the hands are still empty). The dodge is not a tool: DodgeEnabled and CombatEnabled keep it. The fists punch only while both CombatEnabled and ToolsEnabled are true. Use it for safe zones, lobbies and cutscenes. It lasts for the rest of the session, through respawns. */
	toolsEnabled: boolean | undefined;
	/** Whether the player has their worn top tucked in under their bottoms (their Tuck in switch in the avatar editor, off by default). false when no top is worn or their look has not arrived. A top its creator made untuckable stays out whatever this says. Read-only. (server only) */
	readonly topTucked: boolean;
	/** The player's verified Mantle account id (a plain UUID). */
	readonly userId: string;
	/** How fast the character runs, in centimeters per second (375 unless a script changes it); walking, sprinting and crouching scale with it. nil while the player has no character. Setting it (server only) clamps to 0..1500 and lasts for the rest of the session, through respawns; 0 stops the character moving. */
	walkSpeed: number | undefined;
	/** Whether pressing jump in the air while pushing into a wall within 50 cm bounces the player off it (false unless a script changes it); nil while the player has no character. The bounce sends them 5 m/s away from the wall and 1.4 times the jump speed up, and walking input is ignored for 0.3 s so it keeps its speed. A wall can be jumped from once until the player lands or bounces off a different one. It works in any play style, and out of one. Setting it (server only) lasts for the rest of the session, through respawns. */
	wallJump: boolean | undefined;
	/** How deep the water is where the character stands: how far the water's resting surface (waves left out) is above its feet, in centimeters. 0 on dry ground, through a climb or vault, while ragdolled, and while it sits in a seat (a car or boat), however deep the water around the seat is. A swimmer reads the depth over its feet, not the depth to the bottom. nil while the player has no character. Read-only. About 100 is waist deep on a standard character. */
	readonly waterDepth: number | undefined;
	/** What the player is wearing: slot name ("hair", "top", "footwear", "socks", "legwear", "outerwear", "gloves", "acc_hat", ..., "acc_eyes", "acc_ear_l", "acc_ear_r", "acc_nose", "acc_wrist_l", "acc_wrist_r", "acc_ring") to item id. Empty when nothing is worn or their look has not arrived. Read-only; a fresh table on every read. Player.TopTucked and Player.RingFinger say how the top and the ring are worn. (server only) */
	readonly wearing: Record<string, string>;
	/** The ammo state of the player's held weapon changed: a shot, a reload starting or finishing, a pickup, a different Tool in the hands, or an attachment or stat change that resized the magazine. Fires on the server and on every client, at most once per frame per player; read the numbers with Player:GetAmmo. */
	readonly ammoChanged: Signal<[player: Player]>;
	/** An attribute on this player changed (value is nil when removed). Fires on the server and on every client. When the player leaves, their attributes go with them: the server doesn't fire it then, but a client may fire it with nil for each one. */
	readonly attributeChanged: Signal<[name: string, value: any]>;
	/** The character's Breath changed: holding it underwater, getting it back at the surface or a script setting it. It reports steps of about half a percent of MaxBreath, not every frame. Fires on the server and on every client while BreathEnabled is true. */
	readonly breathChanged: Signal<[player: Player, old: number, new: number]>;
	/** The character's Breath is full again after it had used some. Fires on the server and on every client. */
	readonly breathRestored: Signal<[player: Player]>;
	/** The player has a fresh character, ready for weapons, attributes or a teleport: the first one when they join (or when Player:Spawn gives it), and every one after a death, Player:Respawn or Player:Spawn. character is the same Entity as Player.Character. Fires on the server, the tick after the character appears and after PlayerAdded for a player who just joined. Players:OnCharacter also covers characters that already exist. (server only) */
	readonly characterAdded: Signal<[player: Player, character: Entity]>;
	/** A clip PlayClip started on the player ended, on the server. clip is the name you gave. reason is "finished" (it played out), "stopped" (StopClip), "replaced" (a new PlayClip, an emote, or a change of body: another avatar, or their own again), "moved" (StopOnMove and the player moved), "action" (death, a seat or a knockdown took the body; an attack, reload or aim; a climb, vault, dodge or hit reaction ended a full-body clip), "failed" (a clip still downloading when it was played never arrived, or was made for another skeleton) or "removed" (the player left or their character was replaced). A looping clip never finishes. (server only) */
	readonly clipEnded: Signal<[player: Player, clip: string, reason: string]>;
	/** A clip PlayClip started on the player crossed a marker its creator put in it, on the server, at the time the marker was set (a loop fires it every pass). name is the marker: "impact", the moment a swing lands. A slot, an extra, a place clip or a pack clip fires it when its creator set an "impact" marker in it (a built-in clip has none). Footstep markers stay on the player's own machine and fire nothing. (server only) */
	readonly clipEvent: Signal<[player: Player, clip: string, name: string]>;
	/** The character crouched (the key, a slide or ForceCrouch). Fires on the server and on every client. */
	readonly crouchStarted: Signal<[player: Player]>;
	/** The character stood up from a crouch. Fires on the server and on every client. */
	readonly crouchStopped: Signal<[player: Player]>;
	/** The character was hurt, on the server. amount is what got through Armor (the Shield and health took it between them), so a hit the shield soaked up still counts; a killing hit fires Damaged first and then Died. damageType is the hit's tag ("Bullet", "Melee", "Explosion", ..., or your own) and attacker the player who dealt it, or nil. weapon is the Tool id of the weapon that dealt the hit and round the name of the round loaded on it when it fired (Backpack:SetRound), so a script can tell a fire arrow from a plain one; both nil for a hit that was not a weapon's, round nil for a weapon with none loaded (weapon and round: script API 1.77). bone is the bone the hit struck (a melee swing: the bone nearest where it landed) and region its body part ("Head", "Body" or "Limb"); both nil for a hit that named no bone, such as a blast, a car or a script's (script API 1.113). Not fired for a hit a held guard blocked, friendly fire that was switched off, a hit Players:OnDamaging blocked, or Health set directly. (server only) */
	readonly damaged: Signal<[player: Player, amount: number, damageType: string, attacker: Player | undefined, weapon: string | undefined, round: string | undefined, bone: string | undefined, region: string | undefined]>;
	/** The character's Thirst reached 0: from now on it takes ThirstDamage every second until something fills it. Fires on the server and on the player's own machine. */
	readonly dehydrated: Signal<[player: Player]>;
	/** The player's character died, on the server and on every client. killer is the player whose damage finished it (a weapon, or TakeDamage with a source); nil for falling out of the world, Kill, Health set to 0, or their own damage. damageType is the tag of the killing hit ("Bullet", "Melee", "Explosion", ..., or your own); "Generic" when nothing named one. */
	readonly died: Signal<[player: Player, killer: Player | undefined, damageType: string]>;
	/** The player's dimension changed (Player.Dimension, or a vehicle they ride moved with Entity.Dimension). Fires on the server and on every client; old and new are the dimensions. */
	readonly dimensionChanged: Signal<[player: Player, old: number, new: number]>;
	/** The player dodged (roll false: one tap of the dodge key) or rolled (roll true: a double tap), on the server, as it starts. For the first half second of it nothing hurts them. DodgeEnabled false stops the key; a firearm, or a weapon with no dodge animation, never dodges. (server only) */
	readonly dodged: Signal<[player: Player, roll: boolean]>;
	/** The player's telekinesis let go of what it lifted, on the server. how is "thrown" (left mouse threw it along the crosshair; a player or an NPC: the way the movement keys point), "slammed" (Q again drove it into the ground), "choked" (a player or an NPC only: Q held half a second) or "dropped" (the hold ran out: 5 seconds for a prop, 3 for a player or an NPC; or a stun, a knockdown, a dodge, a hit on the caster while holding a player or an NPC, putting the staff away, StaffExtraEnabled false, anchoring the prop, NPC.Liftable false, or the target's own death or knockdown ended it). target is nil once the prop, player or NPC is gone. 1.55: a gravity gun's let-go fires it too, with how "launch" (left mouse threw the prop), "drop" (right mouse let it fall) or the reason the hold ended: "timeout", "holstered", "removed", "dead", "hit", "too_far", "lost" (the prop was destroyed or anchored), "not_grabbable", "disabled" (GrabEnabled false), or the holder's stun, knockdown, swimming or seat. 1.87: physics mode's let-go fires it too (via "physics_mode"), with how "thrown" (left mouse threw the prop), "dropped" (right mouse let it fall), "forced" (PhysicsMode:ForceDrop, from any of the three), "stopped" (PhysicsMode:Stop), "physics_mode" (PhysicsMode:Start ended a gun's or staff's hold), "hit" (the holder was hit), "stood_on" (the holder stands on the prop), "too_far", "too_heavy" (a second PhysicsMode:Start lowered MaxMass below the prop's mass), "lost" (the prop was destroyed or anchored), "not_grabbable", or the holder's stun, knockdown, swimming, seat or death. via is "physics_mode", "gravity_gun" or "telekinesis" and ends the arguments; a handler that takes fewer is unchanged). 1.121: a prop held in the hand (Entity.Holdable, via "hand") ends with how "thrown", "dropped", "forced", "hit", "stood_on", "too_far" (it was caught on something), "lost" (the prop was destroyed or anchored, or the player left or lost that character), "not_holdable" (Entity.Holdable was set false), or the holder's stun, knockdown, swimming, seat or death. (server only) */
	readonly dropped: Signal<[player: Player, target: Entity | undefined, how: string, via: string]>;
	/** The character stepped, fell, jumped or swam into water: its feet went in (WaterDepth past 2 cm), wading included, or it started swimming. It fires again only after LeftWater. Getting out of a seat into the water fires it too, and so does a new character that spawns in water. Fires on the server and on every client (each from its own copy of the character, so a client can hear it a moment before or after the server, and rarely an extra EnteredWater and LeftWater pair at the edge of a swim). On a client, another player's signals start over when that player comes into view: one already in the water then fires EnteredWater there, and one that goes out of view fires no LeftWater. Use it for a splash, a wet look or a zone rule. */
	readonly enteredWater: Signal<[player: Player]>;
	/** A grab the player tried was refused, on the server: they pressed to grab (physics mode's left mouse, the gravity gun's, or a staff's Q) and nothing was lifted. target is the Entity the aim was on, nil when there was none (or it has no Entity). reason is "cooldown", "busy" (another grab of theirs already holds a prop), "no_target" (the aim is on nothing in reach), "no_aim" (there was no aim to use), "character" (a player or an NPC; physics mode and the gun refuse them), "not_a_prop" (a vehicle or anything that is not a physics prop), "anchored", "too_heavy", "too_far", "held" (another player holds it), "not_grabbable" (Entity.Grabbable is false), or the holder's own state, for example "disabled", "dead", "stunned", "knocked_down", "swimming", "seated", "sliding" or "traversing". via is "physics_mode", "gravity_gun" or "telekinesis". A press that does nothing for another reason (a swing under way, no extra) is not reported. 1.121: a refused try at holding a prop in the hand is reported via "hand", with the same reasons and "not_holdable" (Entity.Holdable is not true). (server only) */
	readonly grabRefused: Signal<[player: Player, target: Entity | undefined, reason: string, via: string]>;
	/** The character's health changed: damage, healing, Health set, or a respawn's refill. Fires on the server and on every client. */
	readonly healthChanged: Signal<[player: Player, old: number, new: number]>;
	/** The character's Hunger changed: draining, a script setting it or a consumable filling it. It reports steps of about half a percent of MaxHunger, not every frame. Fires on the server and on the player's own machine. */
	readonly hungerChanged: Signal<[player: Player, old: number, new: number]>;
	/** The player picked up another device (InputDevice). Fires on the server and on that player's own client, and on the server when it first hears which one a player who just joined has. Example: player.InputDeviceChanged:Connect(function(who, device) print(device) end) */
	readonly inputDeviceChanged: Signal<[player: Player, device: string]>;
	/** The character jumped: the jump key, Player:Jump, a double jump or a wall jump (a Launch is not a jump). Fires on the server and on the player's own client, not on other players' clients. */
	readonly jumped: Signal<[player: Player]>;
	/** The character came down onto the ground after being in the air (a jump, a fall, a Launch). fallSpeed is how fast it was falling as it hit, in centimeters per second (FallDamageSpeed is the same measure). Not fired for landing in water. Fires on the server and on the player's own client, not on other players' clients. */
	readonly landed: Signal<[player: Player, fallSpeed: number]>;
	/** The character's feet came out of the water (WaterDepth back to 0 and not swimming), or it sat in a seat. A climb or vault out of the water reports it when the character lands on dry ground. A character that dies in the water reports nothing more; its next one starts dry. Fires on the server and on every client. */
	readonly leftWater: Signal<[player: Player]>;
	/** The player's telekinesis lifted target, on the server: a physics prop that is not anchored (anchor a prop to keep it safe), another player (their character's Entity; a staff whose liftPlayers is false lifts no players), or a script NPC (its Entity: NPCs:FromEntity gives the NPC; NPC.Liftable false keeps one safe). target is nil for a prop scripts have no Entity for. Dropped follows when they let it go. 1.55: a gravity gun's grab fires it too (a physics prop only; Entity.Grabbable false keeps a prop safe from the gun and the staff alike). 1.87: via says which grab it was: "physics_mode" (PhysicsMode:Start), "gravity_gun" or "telekinesis" (a staff). A handler that takes fewer arguments is unchanged. 1.121: picking up a prop to hold it in the hand (Entity.Holdable) fires it too, via "hand". (server only) */
	readonly lifted: Signal<[player: Player, target: Entity | undefined, via: string]>;
	/** The character's Breath reached 0: from now on it takes DrownDamage every second until it surfaces. Fires on the server and on every client. */
	readonly outOfBreath: Signal<[player: Player]>;
	/** The player's guard parried a melee hit, on the server: the hit landed in the first 0.3 seconds after they raised the guard (once per raise, and only when the guard had been down for half a second before it). The hit does no damage, and the attacker is thrown back and cannot attack, block or dodge until they recover. attacker is the player whose swing was parried, nil when it has none. Guns, spells and explosions are never parried. (server only) */
	readonly parried: Signal<[player: Player, attacker: Player | undefined]>;
	/** The character was knocked down (Ragdoll, a hard hit, a blast, or being thrown off a vehicle). Fires on the server and on every client. */
	readonly ragdolled: Signal<[player: Player]>;
	/** A knocked-down character stood back up (its time ended or Recover was called). It does not fire if the character died while down: Died does. Fires on the server and on every client. */
	readonly recovered: Signal<[player: Player]>;
	/** The player got a fresh character after a death or a Respawn call, on the server. Not fired for the first character a player gets when they join. (server only) */
	readonly respawned: Signal<[player: Player]>;
	/** The round loaded on the player's held gun or bow changed: a script loaded or cleared it, a different Tool with another round came into the hands, or a dropped weapon was picked up with its round. Fires on the server and on every client, at most once per frame per player; read it with Player:GetRound. */
	readonly roundChanged: Signal<[player: Player]>;
	/** The character started sprinting. Fires on the server and on every client. */
	readonly sprintStarted: Signal<[player: Player]>;
	/** The character stopped sprinting: the key let go, stamina ran out, SprintEnabled turned off, or it stopped moving. Fires on the server and on every client. */
	readonly sprintStopped: Signal<[player: Player]>;
	/** The player used their staff's extra on Q (gamepad D-pad up), on the server, as it starts. extra is the weapon's extra: "telekinesis", "blink", "heal", "dash" or "levitate" (a press that ends a float fires nothing). Not fired for a press that did nothing (StaffExtraEnabled false, the cooldown, nothing to lift, nowhere to blink to, full health, stunned, knocked down, swimming, sliding, seated or in a vehicle). (server only) */
	readonly staffExtraUsed: Signal<[player: Player, extra: string]>;
	/** The character's Stamina changed: sprinting, resting, a jump's cost or a script setting it. It reports steps of about half a percent of MaxStamina, not every frame. Fires on the server and on every client while StaminaEnabled is true. */
	readonly staminaChanged: Signal<[player: Player, old: number, new: number]>;
	/** The character's Hunger reached 0: from now on it takes HungerDamage every second until something fills it. Fires on the server and on the player's own machine. */
	readonly starving: Signal<[player: Player]>;
	/** The player's stun is over, on the server: it ran out, or a knockdown, a death or putting the weapon away ended it early. (server only) */
	readonly stunEnded: Signal<[player: Player]>;
	/** The player's guard was broken into a stun, on the server: until StunEnded they cannot move, attack or block, but can still look around, and hits still hurt them. A weapon whose stunSeconds is 0, or a hold with no stun animation, breaks the guard without a stun and does not fire this. (server only) */
	readonly stunned: Signal<[player: Player]>;
	/** The character's head came back out of the water after WentUnderwater (IsUnderwater turned false), or it left the water or sat in a seat while under. Always before LeftWater. Fires on the server and on every client. */
	readonly surfaced: Signal<[player: Player]>;
	/** The character's Thirst changed: draining, a script setting it or a consumable filling it. It reports steps of about half a percent of MaxThirst, not every frame. Fires on the server and on the player's own machine. */
	readonly thirstChanged: Signal<[player: Player, old: number, new: number]>;
	/** The swimming character's head went under the surface: IsUnderwater turned true, the moment Breath starts draining when BreathEnabled is on. Always after EnteredWater. Fires on the server and on every client. Use it for an underwater sound, a screen tint or a drowning timer of your own. */
	readonly wentUnderwater: Signal<[player: Player]>;
	/** Fade this player's screen to a color and back (server only), as Camera:Fade does on their own client: player:FadeScreen({To = 1, Duration = 0.4, Audio = true}), move them, then player:FadeScreen({To = 0}). options: To (how covered the screen ends, 0 clear to 1 solid color, default 1), Duration (seconds, 0 to 60, default 0.5; 0 cuts), Color ("#RRGGBB", default black), Audio (default false: true turns all in-game sound down with the picture, all the way at 1; voice chat is not faded; a later fade back toward clear brings the sound up with the picture) and Hold (default true: the screen stays at To once there; false clears it when the fade ends, for a flash). The fade runs from wherever the screen is now, so a fade back in started halfway through a fade out turns back without a jump, and a new fade replaces the last one, its color at once. A fade ending at 0 clears the screen and the sound. Only the 3D picture fades: the HUD, script UI (labels placed in the world included) and the Esc menu draw over it and stay usable. It is kept through a respawn (so a fade can cover one) and clears at once when the script that made it stops. An unknown option or a value of the wrong type is an error that names it. The player's client scripts can fade too; the last fade wins. Does nothing for a player who has left. (server only) */
	fadeScreen(options?: { to?: number | undefined; duration?: number | undefined; color?: string | undefined; audio?: boolean | undefined; hold?: boolean | undefined } | undefined): void;
	/** Hold the player crouched (true) or standing (false) whatever they press, until ReleaseCrouch. A player held crouched can still walk (sprinting is off while crouched); one held standing cannot crouch or slide. CrouchEnabled false wins over a crouch hold. Returns false when the player has no character on foot. The hold ends with the character: a respawn gives the key back. (server only) */
	forceCrouch(crouched: boolean): boolean;
	/** Where the player is aiming, on the server: the crosshair ray the server uses for that player's weapons, whether or not they hold one. Origin is near the player's eye (the camera's spot on that ray, kept within about a metre of the eye and never behind a wall the player stands against), Direction the unit direction the crosshair points (under a top-down or side-scrolling play style, the way the player aims). The client keeps it current as they look around, standing still too, so it is at most a frame or two behind what they see, and in a passenger seat too. nil when the player has no character, and while they drive a vehicle. Use it to cast an ability where the player aims, "use" what they look at, or check a laser on the server, instead of trusting a ray a client sends. Example: `local aim = player:GetAim() if aim then local hit = World:Raycast(aim.Origin, aim.Direction * 5000) end`. (server only) (server only) */
	getAim(): { origin: Vector3; direction: Vector3 } | undefined;
	/** The ammo of the weapon in the player's hands: toolId, rounds (in the magazine), magazineSize (what a full magazine holds now, after any attachment or stat change), reserve (rounds outside the magazine) and reloading. nil when the Tool in the hands has no magazine (a sword, bare hands) and while the player has no character. Works on the server and on every client for any player, so a client script can draw its own ammo readout after UI:SetBuiltInHUD(false, "ammo"); AmmoChanged says when to read it again. */
	getAmmo(): { toolId: string; rounds: number; magazineSize: number; reserve: number; reloading: boolean } | undefined;
	/** A custom value stored on the player, or nil. Works on the server and every client, for any player. */
	getAttribute(name: string): any;
	/** Every custom value stored on the player, as a table of name = value (empty when none). Works on the server and every client, for any player. */
	getAttributes(): Record<string, any>;
	/** The clip PlayClip started and that still plays (as you named it), or nil. A clip that played out, was stopped or was replaced is gone. (server only) */
	getClip(): string | undefined;
	/** The round a script loaded on the gun or bow in the player's hands (Backpack:SetRound): ToolId, Name, DamageMultiplier, Speed (the projectile speed multiplier) and Color ("#RRGGBB", absent when the round has none). nil when the Tool in the hands has no round loaded, and while the player has no character. Works on the server and on every client for any player, so a client script can show the round in its own UI; RoundChanged says when to read it again. */
	getRound(): { toolId: string; name: string; damageMultiplier: number; speed: number; color?: string | undefined } | undefined;
	/** Raise the character's health by amount, up to MaxHealth. Never brings a dead character back (use Respawn). Returns false when the player has no character on foot, is dead, or is already at full health. (server only) */
	heal(amount: number): boolean;
	/** Whether the viewer sees this player's character: both are in the same dimension and it is not hidden for the viewer with SetVisibleFor. A player always sees themselves. (server only) */
	isVisibleFor(viewer: Player): boolean;
	/** Make the character jump exactly as if the player pressed the jump key: the same jump height (JumpHeight), pose, double jump and wall jump rules, the stamina cost (JumpStaminaCost) and the same refusals. Returns true when it jumps and false when it does not: no character on foot, dead, stunned, seated, swimming, in the air with no jump left, held crouched by ForceCrouch, or too tired for JumpStaminaCost. A crouched or sliding character stands and jumps as the key does. Call it again for the next jump; it does not repeat on its own. (server only) */
	jump(): boolean;
	/** Remove the player from the session with a message. (server only) */
	kick(reason?: string | undefined): void;
	/** Kill the character outright: Died fires with no killer, and the place's respawn rules take over as for any other death. Returns false when the player has no character on foot or is already dead. While HealthEnabled is false it does nothing, prints a warning to the script output and returns false. (server only) */
	kill(): boolean;
	/**
	 * Send the character flying with velocity (centimeters per second) added to the speed it has, and it stays on its feet: it falls, steers in the air and lands as after a jump, with no knockdown (Ragdoll is the one that knocks it down). options.Override true sets its speed to velocity instead of adding to it, and options.OverrideZ true does that for the up and down part only (a jump pad that always throws to the same height, however fast the player fell onto it). Each part of velocity clamps to -10000..10000. It is a one-off push, not a force to call every frame: two launches before the character next moves add up (an override in the second still replaces its parts). The server decides it and the player's own machine is brought along with its next movement update, about one round trip later. Works while InputEnabled is false. A launch is a fall like any other, so with FallDamage on a high one hurts when it lands: the example below comes down at about 1500 cm/s, 15 health at FallDamage 5 and the default FallDamageSpeed. Returns false when the player has no character on foot, is dead, knocked down, seated, swimming (the water would take them straight back) or in the middle of a vault or climb. Use it for jump pads, launchers, knockback and blasts that push without knocking down.
	 * Example: player:Launch(Vector3.new(0, 0, 1500), {OverrideZ = true}) (server only)
	 */
	launch(velocity: Vector3, options?: { override?: boolean | undefined; overrideZ?: boolean | undefined } | undefined): boolean;
	/** Call handler with the player's attribute value now and every time it changes. The easy way to keep a HUD or nameplate in sync. */
	observeAttribute(name: string, handler: (value: any) => void): Connection;
	/** Play a clip on the player's body, on the server, and tell everyone (a player who joins later sees it in step). On a player in a human avatar, clip is a place clip id (ast_...) made on the UEFN mannequin, or a built-in clip: "pickup", "drink", "use", "sit_bench" (loops), "fidget" or "look_around". On a Custom avatar (SetAvatar), clip is one of its slots ("roar", "attack"), "slot:N" (the Nth clip of a slot, from 0), one of its extras by name, or a place clip id made on the avatar's own skeleton. On either, clip can be "<pack>/<name>": the clip named name in the animation pack the place pins under the storage name pack (an avatarStorage entry of kind animPack), made on the body's skeleton. Options: Layer "full" (the whole body, the default) or "upper" (the upper body: from spine_01 up on a human, from the avatar's upper-body bone up on a Custom avatar, which plays it full when it has none; the legs keep moving); Loop (left out: a slot's own rule, so an attack plays once and a walk loops; a place clip plays once); PlayRate (0.1 to 4, 1 by default); StartOffset (seconds into the clip); BlendIn and BlendOut (seconds, 0 to 2, 0.2 when left out: the fade into the clip and out of it); StopOnMove (stop when the player moves or leaves the ground); KeepTool (a full-body clip on a human puts the held tool away unless KeepTool is true; a Custom avatar holds no tool). The clip ends early when the player dies, is knocked down or sits, when they attack, reload or aim, and (a full-body clip) when they climb, vault or dodge or react to a hit; an upper-body clip steps aside for a climb or vault and comes back after it. The last call wins: a new clip replaces the one that plays (ClipEnded "replaced"), an emote replaces the clip and a clip the emote. Returns false, and plays nothing, with a reason in the script log, when the clip is unknown or made on another skeleton (a pack the place does not pin, or a name the pack lacks, is unknown), or the player is dead, knocked down or seated. (server only) */
	playClip(clip: string, options?: { layer?: string | undefined; loop?: boolean | undefined; playRate?: number | undefined; startOffset?: number | undefined; blendIn?: number | undefined; blendOut?: number | undefined; stopOnMove?: boolean | undefined; keepTool?: boolean | undefined }): boolean;
	/** Knock the character down: it goes limp for everyone, the player cannot move or act, and when the time is up (or Recover is called) it stands back up where it lies with a get-up animation. seconds is how long to stay down, 0.1 to 300; leave it out to stay down until Recover (at most five minutes). velocity is an optional shove in centimeters per second; without it the character keeps the speed it had. Ragdolled fires now and Recovered when it gets up. Returns false when the player has no character on foot, is dead, is sitting in a vehicle or is already knocked down. (server only) */
	ragdoll(seconds?: number | undefined, velocity?: Vector3 | undefined): boolean;
	/** Stand a knocked-down character back up now, wherever it lies; Recovered fires when it is up. Safe to call at any time. Returns false when the character was not knocked down. (server only) */
	recover(): boolean;
	/** Give the player the crouch key back after ForceCrouch. Returns false when the player has no character on foot. (server only) */
	releaseCrouch(): boolean;
	/** Give the player a fresh character with full health right now, alive or dead: at position when given, otherwise at the spawn point the place's respawn mode picks. The old character (or a corpse waiting for its respawn) is removed. Returns false when the player is driving a vehicle (eject them first) or cannot be spawned, and, changing nothing, when position is outside the world (below the kill floor or past its edge). (server only) */
	respawn(position?: Vector3 | undefined): boolean;
	/** Store a custom value on the player (numbers, strings, booleans, Vector3, tables); nil removes it. It lasts the player's whole session, through respawns, and every client can read it, so it suits coins, level, class or a team for a HUD or nameplate. Up to 64 per player, about 2 KB each (name included), and they count toward the place's State limits. Errors on a function or anything else that can't be sent to clients, on a table nested more than 16 levels, or past a limit. Example: player:SetAttribute("coins", 10) (server only) */
	setAttribute(name: string, value: any): void;
	/** Turn the player into the Custom avatar the place stores under name: its own body and animations, its own size (the collision shape is fitted to the body). Leave name out, or pass nil, to put the player back in their own avatar. It lasts through death and respawn until it is set again, and ends when the player leaves. name may also be an avatar body the place stores as an avatarItem (a human MetaHuman or mannequin body): the player then wears it for the visit, as Avatar:SetLook with that body does, at the version the place stored, with its usual human animations. Returns false, and changes nothing, when name is not an avatar of this place's avatarStorage, the player is dead, or there is no room where they stand for a Custom avatar's size. Clothing and tools are not shown on a Custom avatar. (server only) */
	setAvatar(name?: string | undefined): boolean;
	/**
	 * Changes how this player's camera and movement work. style is "Default" (Mantle's own first and third person play), "TopDown" (a high camera over the character; WASD and the left stick move relative to the screen; the mouse cursor or the right stick aims, and a Tool in hand always faces the aim; the mouse wheel and R3 zoom) or "SideScroll" (a side-on camera that follows the character along a flat path; A and D or the left stick walk along it, W and S do nothing on foot, and the character is held to the path). Any other name is an error. A place can start every player in a style (settings.playStyle in the place file); this overrides it for one player, and "Default" is the normal camera even in a top-down place. It lasts through respawns until the script that set it stops, when the player goes back to the place's style. Calling it with another style replaces the old one (the camera cuts, with no blend); calling it again with the same style replaces its options, and an option you leave out takes its default, not the previous value. Returns false while the player has no character; the style still applies from their next spawn.
	 * TopDown options: Distance (cm from the character, default 1400), MinDistance and MaxDistance (the zoom limits, 800 and 2400; Distance must sit between them, and setting both to Distance locks the zoom), all 400 to 5000; Pitch (degrees down, 20 to 89, default 55); Yaw (the world heading screen-up points along, any number, default 0, where 0 is world +X); FieldOfView (30 to 90, default 60); ClickToMove (default false: when true, a tap of the middle mouse button walks to the ground under the cursor along a path and holding it follows the cursor; the right button still aims down sights) and HideWalls (default true: what stands between the camera and the character is hidden on that player's own screen, and shows again just after it clears). An unknown option, the wrong type, an out-of-range value or Distance outside the zoom limits is an error that names the option. SideScroll options: Path (a list of 2 to 64 positions joined by straight segments; it is flat, so each point's Z is ignored and the character keeps its own height; every segment must be at least 50 cm long; left out, the path is the line along world +X through where the character stands when the style is applied), Distance (how far the camera sits to the path's right, so the path runs left to right on screen; 300 to 5000, default 1000), Height (how far above the character it looks, -500 to 1000, default 100), LookAhead (how far ahead of the character, in the way it faces, the camera aims; 0 to 1000, default 150), FieldOfView (30 to 120, default 65) and Bounds ({Min, Max}: the camera stops at these distances along the path, in cm from its first point, so they must sit within 0 to the path's length with Min below Max, and they need a Path; only the camera stops there, walls stop the player). A character within 2 m of the path moves onto it over a fifth of a second when the style starts or it respawns; farther away it is moved to the nearest point. Mouse look and the camera-mode keys do nothing in SideScroll, aiming down sights is off in SideScroll for a gun, and for a bow or staff whose aim button zooms (the aim button still guards with a melee weapon or bare hands), the mouse and the right stick aim instead, and a jump pressed up to 0.16 s after walking off a ledge still counts as a ground jump (see Player.DoubleJump and Player.WallJump for more); a jump at a ledge in reach climbs it as everywhere else (and no jumping while the climb plays), and a jump at a wall with no ledge is a wall jump (Player.WallJump). SetPlayStyle may be called at most 10 times a second for each player; more is an error. While the player sits in a vehicle the style pauses, and it resumes when they get out. Camera:Reset() on the player's client returns to the play style's camera, not Mantle's own. "Default" takes no options. (server only)
	 */
	setPlayStyle(style: string, options?: { distance?: number | undefined; minDistance?: number | undefined; maxDistance?: number | undefined; pitch?: number | undefined; yaw?: number | undefined; fieldOfView?: number | undefined; clickToMove?: boolean | undefined; hideWalls?: boolean | undefined; path?: (Vector3)[] | undefined; height?: number | undefined; lookAhead?: number | undefined; bounds?: { min: number; max: number } | undefined }): boolean;
	/** Hide (false) or show again (true) this player's character for one viewer only: the viewer's machine is not sent it (no model, nameplate, held tool or minimap dot), also after a respawn (a body left behind too). A vehicle they drive is the vehicle's own: hide it with Entity:SetVisibleFor as well, or the viewer still sees it (and its dot) move. Everyone else is unchanged, and it can't show a player in another dimension. Their voice is not changed (use Voice:MuteFor), and they stay in the player list. Errors when viewer is the player themselves, past 1024 hidden things at once, or when the server can't keep it apart, changing nothing. Lasts until either player leaves. Example: ghost:SetVisibleFor(hunter, false). (server only) */
	setVisibleFor(viewer: Player, visible: boolean): void;
	/** Give a player who has no character one now: at position (facing yaw degrees, else the way the place's spawn point faces) when given, otherwise where Respawn:SetSpawnPicker's picker or the place's spawn points say. Use it with Players.AutoSpawn set false, once the player has picked a character. CharacterAdded fires for it. Returns false when the player already has a character, a corpse or a vehicle (Player:Respawn replaces a character), when called from inside the spawn picker, when position is outside the world (below the place's kill floor or past its edge), or when no character could be spawned. Example: Players.AutoSpawn = false; Players.PlayerAdded:Connect(function(p) menu:Show(p) end); -- later, when they pick: p:Spawn() (server only) */
	spawn(position?: Vector3 | undefined, yaw?: number | undefined): boolean;
	/** Stop the clip PlayClip started on the player; ClipEnded fires with "stopped". blendOut (seconds, 0 to 2) is how long the body takes to fade out of the clip; left out, the clip's own BlendOut (0.2 s by default). Returns false when nothing played. (server only) */
	stopClip(blendOut?: number | undefined): boolean;
	/** Hurt the character through the same path weapons use, so the game's damage rules apply: friendly fire, Armor, then Shield, then health. source is the player to credit: if this hit kills, Died names them as the killer. damageType tags the hit for Damaged and Died ("Generic" when left out); use a built-in such as "Bullet", "Melee", "Explosion", "Fall", "Vehicle", "Area", "Magic", "Drown", "Hunger" or "Thirst", or any word of your own up to 32 characters, such as "Poison". Returns false when the player has no character on foot (respawning or driving), is already dead, or nothing got through (friendly fire off, or Armor 100). (server only) */
	takeDamage(amount: number, source?: Player | undefined, damageType?: string | undefined): boolean;
	/** Move the player's character instantly. Always lands exactly at position, even inside solid geometry; returns false only when the player has no character to move right now. (server only) */
	teleport(position: Vector3): boolean;
}

/** Returned by Signal:Connect; call Disconnect to stop listening. */
interface Connection {
	/** False once disconnected. */
	readonly connected: boolean;
	/** Stop calling the handler. */
	disconnect(): void;
}

/** A named network event between server and clients. */
interface Remote {
	/** How many seconds InvokeServer and InvokeClient on this remote wait for an answer before raising an error: 10 unless you set it, from 0.1 to 60 (a value outside is clamped). Each machine keeps its own: a client script sets its own calls' timeout, a server script the server's. */
	invokeTimeout: number;
	/** The remote's name. */
	readonly name: string;
	/** The function that answers the server's InvokeClient on this remote, called handler(...) with the arguments the server sent; what it returns goes back to the server. It may wait. An error it raises reaches the server as an error. One handler per remote: setting it again replaces the last one, and nil removes it. Example: Net:Remote("Ask").OnClientInvoke = function(question) return "yes" end (client only) */
	onClientInvoke: (...args: any[]) => any;
	/** The function that answers InvokeServer on this remote, called handler(player, ...) with the arguments the client sent; what it returns goes back to the caller. It may wait (task.wait, a DataStore read), and the caller waits too, up to its timeout. An error it raises reaches the caller as an error and is reported here as well. One handler per remote: setting it again replaces the last one, and nil removes it. It stops answering when its script stops. Calls that arrive while none is set wait for one, as long as their caller waits; a handler that finishes after its caller gave up still ran. The arguments come from the player: check them. Example: Net:Remote("Shop").OnServerInvoke = function(player, item) return prices[item] end (server only) */
	onServerInvoke: (player: Player, ...args: any[]) => any;
	/** The server fired this remote to this player (client only). (client only) */
	readonly onClientEvent: Signal<[...args: any[]]>;
	/** A client fired this remote (server only). (server only) */
	readonly onServerEvent: Signal<[player: Player, ...args: any[]]>;
	/** Send arguments to every player's OnClientEvent handlers. (server only) */
	fireAllClients(...args: any[]): void;
	/** Send arguments to one player's OnClientEvent handlers. (server only) */
	fireClient(player: Player, ...args: any[]): void;
	/** Send arguments to the server's OnServerEvent handlers. (client only) */
	fireServer(...args: any[]): void;
	/** Ask one player's client and wait for its answer: sends the arguments to this remote's OnClientInvoke handler on that player's client and returns what it returns. The answer comes from the player's own machine, so a cheater can make it anything: check it like any FireServer argument and never trust it for money, damage or permissions. Raises an error when the handler fails, when the player leaves before answering, or when no answer comes within InvokeTimeout seconds (10 by default), so the server never waits for ever. JavaScript: await remote.invokeClient(player, ...); Python: answer = yield from remote.invoke_client(player, ...). Example: local ok, team = pcall(remote.InvokeClient, remote, player, "Pick a team") (server only) */
	invokeClient(player: Player, ...args: any[]): Promise<any>;
	/** Ask the server and wait for its answer: sends the arguments to this remote's OnServerInvoke handler and returns what it returns. Raises an error (catch it with pcall in Luau, try in JavaScript and Python) when the handler fails (the message says why), when no answer comes within InvokeTimeout seconds (10 by default), or when the arguments can't be sent (the same values and 64 KB limit as FireServer). A call made before the server's script has set OnServerInvoke waits for it, up to the timeout. Invokes count towards the same 60-a-second limit as FireServer. In JavaScript it returns a Promise: await remote.invokeServer(...). In Python it is a generator: answer = yield from remote.invoke_server(...). Example: local price = Net:Remote("Shop"):InvokeServer("sword") (client only) */
	invokeServer(...args: any[]): Promise<any>;
}

/** One joint between physics entities, from Constraints:Create or Constraints:FromEntity (server only). */
interface Constraint {
	/** The joint broke: something pulled it harder than its BreakForce. Fires once, on the server; the entities move freely from then on. (server only) */
	readonly broken: Signal<[constraint: Constraint]>;
	/** Remove the joint for good: the entities move freely again, and Broken never fires. A joint a script made also goes when every script restarts. (server only) */
	destroy(): void;
	/** How far a hinge has turned (degrees) or a slider has moved (cm) from where the joint was made, as its Limits and its motor's Target count it: whether a door is open, or where a platform is. An error for a weld, a ball, a rope or a broken joint. (server only) */
	getPosition(): number;
	/** Set a hinge's or a slider's motor from now on: {Mode, Target, MaxForce, MaxSpeed}, as Constraints:Create's Motor. Mode "position" drives the joint to Target (degrees for a hinge, cm for a slider, from where it was made, inside its Limits) at up to MaxSpeed, setting out from where it is now, and "speed" at Target (degrees or cm a second), pushing with at most MaxForce (newton-meters for a hinge, newtons for a slider). Keys left out keep the motor's current values, so SetMotor({Target = 90}) opens a door to 90 degrees; a joint without a motor needs Target and MaxForce (Mode is "position" by default). nil removes the motor, and the joint moves freely again. An error for a weld, a ball, a rope or a broken joint. (server only) */
	setMotor(params?: { mode?: string | undefined; target?: number | undefined; maxForce?: number | undefined; maxSpeed?: number | undefined } | undefined): void;
}

/** One CrowdSpawner's ambient crowd, from Crowds:Get (server only). A backdrop or cinematic crowd, not a gameplay one: use script NPCs for anything players interact with. */
interface Crowd {
	/** How much of the spawner's crowd walks, from 0 (nobody) to 1 (the full count the place set, the default). 0.5 of a crowd of 40 is 20 people. (server only) */
	density: number;
	/** Whether the crowd walks at all. Starts as the spawner's own enabled setting; false removes every one of its people. (server only) */
	enabled: boolean;
	/** True freezes every one of the crowd's people where they stand, the same moment for everyone; false lets them walk on from there. (server only) */
	paused: boolean;
	/** The whole number every player's crowd is made from, 0 to 2147483647. Starts as the spawner's own seed; another seed is another crowd: as many people, on the same lanes, but other people in other places. (server only) */
	seed: number;
}

/** A copy of one of the place's prefabs, from Assets:SpawnLevel. Its pieces are ordinary entities. */
interface LevelInstance {
	/** Which dimension this copy belongs to (Assets:SpawnLevel's Dimension option sets it at the start). At 0 every dimension sees it, like the map; at another number only that dimension's players get it (and inside that, For still narrows it). Every piece follows: a machine that leaves the copy's dimension takes it down, one that enters builds it. Its walls still block everyone on the server, so put copies of different dimensions apart (the same shell at the same spot is fine). Setting it is server only. */
	dimension: number;
	/** This copy's id, the same on every machine. Read-only. */
	readonly id: string;
	/** True once every piece is built on this machine. */
	readonly isLoaded: boolean;
	/** The prefab's name, as passed to Assets:SpawnLevel. Read-only. */
	readonly name: string;
	/** Where its pivot stands, in centimeters. Read-only. */
	readonly position: Vector3;
	/** Its pivot's rotation in degrees (pitch, yaw, roll). Read-only. */
	readonly rotation: Vector3;
	/** Fires once every piece is built on this machine (changes a script made to its pieces before then are in place too). Move a player in after it, or they may fall before the floor is there. It fires once: check IsLoaded before you wait for it. */
	readonly loaded: Signal<[]>;
	/** Remove it and every piece of it, for everyone. Players inside are not moved: teleport them out first, or they fall. Handles to its pieces stop working. (server only) */
	destroy(): void;
	/** Every piece with this tag. */
	findByTag(tag: string): (Entity)[];
	/** The first piece whose name (its label in the editor) matches, or nil (also while the copy is not loaded here). An ordinary Entity: Touched, Visible, Color and SetAttribute all work, and a change on the server reaches everyone. Markers the creator placed as Player Starts are empty pieces you can teleport to. */
	findFirst(name: string): Entity | undefined;
	/** Every piece. */
	getEntities(): (Entity)[];
	/** Whether player's machine gets this copy: true for everyone when it was spawned without For and nobody was taken off. (server only) */
	isVisibleFor(player: Player): boolean;
	/** Build this copy on player's machine (true) or take it down there (false). Adding a player sends the copy as it is now, and Loaded fires on that machine once it is built; a client script there gets the new copy with Assets:GetLevel(id) (a handle to the old one stops working). Taking one off a copy spawned without For hides it from that player only: every other player, players who join later included, still gets it. On a copy spawned with For, players who join later get it only once you add them. The server keeps the copy either way. Errors, changing nothing, when the server can't keep one more copy to a list of players right now. (server only) */
	setVisibleFor(player: Player, visible: boolean): void;
}

/** A marker on the minimap and the full map, from Minimap:AddLocalMarker (a client script's, seen by this player) or Minimap:AddMarker (a server script's, seen by the players it names). Calls on a marker that is gone (removed, or its target was destroyed) do nothing. */
interface Marker {
	/** Takes the marker off the map for good. Its handle does nothing afterward. */
	remove(): void;
	/** Changes the color, "#RRGGBB". It tints an image icon too. */
	setColor(color: string): void;
	/** Changes the icon: "dot", "ring", "arrow", "star", "flag", "diamond", "skull", "home" or "question", or the asset id of an image uploaded with the place. */
	setIcon(icon: string): void;
	/** Changes the label (at most 32 characters, shown on the full map only). An empty string takes it away. */
	setLabel(label: string): void;
	/** Moves the marker to a new target: an Entity, Player or NPC to follow while this client has it, or a Vector3 to sit at. */
	setTarget(target: Entity | Player | NPC | Vector3): void;
	/** Changes who sees a server marker (Minimap:AddMarker): "All", "Team:<name>", a Player or a list of Players. A player who is no longer a viewer has the marker taken off their map at once; one who becomes a viewer is sent it. Only for a server script's marker: a local marker (Minimap:AddLocalMarker) is only ever this player's, so calling this on one is an error. */
	setViewers(viewers: string | Player | (Player)[]): void;
	/** Shows or hides the marker without removing it. */
	setVisible(visible: boolean): void;
}

/** A character NPCs:Spawn made. The server walks and animates it; every player sees it. */
interface NPC {
	/** How much of every hit the NPC shrugs off, as a percent from 0 (none, the default) to 100 (all of it), as Player.Armor. Armor works before the Shield and health. Setting it (server only) clamps to 0..100 and lasts through Respawn. (server only) */
	armor: number;
	/** False once the NPC has been destroyed (Destroy, Entity:Destroy, or it fell out of the world). (server only) */
	readonly exists: boolean;
	/** The NPC's health, from 0 to MaxHealth. Weapons, TakeDamage and Heal change this same value. Setting it clamps to 0..MaxHealth, and 0 kills the NPC with no killer. Setting it on a dead NPC does nothing: use Respawn to bring it back. (server only) */
	health: number;
	/** Whether the water's resting surface is above the top of the NPC's head. Read-only; it looks at the water each time it is read. (server only) */
	readonly isUnderwater: boolean;
	/** Whether a staff's telekinesis can lift the NPC (true unless a script changes it). Lifted, the NPC rises off the floor facing the caster, its walk and its Follow or Attack paused, until it is thrown, slammed, choked (never to death) or dropped; then it gets up and carries on. Set it to false for an NPC that must stay put (a shopkeeper, a boss); setting it while the NPC is held drops it onto its feet. The caster's Player.Lifted and Dropped report the NPC as its Entity (NPCs:FromEntity turns it back into the NPC). (server only) */
	liftable: boolean;
	/** The most health the NPC can have (100 unless a script changes it). Setting it clamps to 1..10000; lowering it below Health lowers Health too, and raising it does not heal. Respawn refills health to this maximum. (server only) */
	maxHealth: number;
	/** The size of the shield pool (0, no shield, unless a script changes it), as Player.MaxShield. Setting it (server only) clamps to 0..10000. A shield above the new size drops to it; raising an existing shield does not fill the pool (set Shield for that), but giving a shield to an NPC that had none starts it full. (server only) */
	maxShield: number;
	/** Where the NPC stands: the middle of its body, in centimeters, as Player.Position reads a character. Read-only: use MoveTo to walk it. (server only) */
	readonly position: Vector3;
	/** Which way the NPC faces, in degrees as (pitch, yaw, roll). It turns to face the way it walks. Read-only. (server only) */
	readonly rotation: Vector3;
	/** The NPC's shield: a pool that soaks up damage (after Armor) before health is touched, as Player.Shield. 0 to MaxShield. Setting it (server only) changes the pool now and clamps to 0..MaxShield; Respawn refills it. (server only) */
	shield: number;
	/** The entity the NPC is attacking now (a player's character entity, or an NPC's entity), or nil. Read-only; set it with Attack and ClearTarget. TargetPlayer gives the player when the target is one. (server only) */
	readonly target: Entity | undefined;
	/** The player the NPC is attacking now, or nil when it has no target or the target is not a player. Read-only. (server only) */
	readonly targetPlayer: Player | undefined;
	/** How fast the NPC walks, in centimeters per second (150 unless a script changes it; a player runs at 375). Clamped to 0..1500; 0 stops it where it is. The walk clip speeds up and slows down with it. (server only) */
	walkSpeed: number;
	/** How deep the water is where the NPC stands: how far the water's resting surface (waves left out) is above its feet, in centimeters; 0 on dry ground. NPCs don't swim: in deep water they walk along the bottom. Read-only; it looks at the water each time it is read. (server only) */
	readonly waterDepth: number;
	/** The NPC swung or fired at its target. damage is the hit's damage (the projectile's, for a ranged NPC) and damageType its tag. Fires at the moment of the attack, on the server only. Use it to play an attack clip or a sound. (server only) */
	readonly attacked: Signal<[npc: NPC, entity: Entity | undefined, player: Player | undefined, damage: number, damageType: string]>;
	/** A clip PlayClip or PlayAssetClip started on this NPC ended. clipId is the clip it played (an NPC clip name such as "turn_left", or an AnimClip asset id) and reason says how: "completed" (a clip without Loop played to its end and the NPC went back to walking and standing on its own), "stopped" (StopClip, the NPC dying, or Respawn) or "replaced" (another PlayClip or PlayAssetClip). A looping clip never completes, nor does one at PlayRate 0. Fires once per clip, on the next frame, on the server only; Destroy ends a clip without it. "completed" needs the clip's length on the server: a dedicated server knows an AnimClip asset's but not the NPC clip names' ("walk", "idle", "turn_left", "turn_right"), whose once-only plays there end only with "stopped" or "replaced". Example: chain a wave into a bow: `npc.ClipEnded:Connect(function(clip, reason) if clip == "wave" and reason == "completed" then npc:PlayAssetClip("bow") end end)`. (server only) */
	readonly clipEnded: Signal<[clipId: string, reason: string]>;
	/** The NPC was hurt, on the server. amount is what got through its armor (its shield and health took it between them); a killing hit fires Damaged first and then Died. damageType is the hit's tag ("Bullet", "Melee", "Explosion", ..., or your own) and attacker the player who dealt it, or nil. weapon is the Tool id of the weapon that dealt the hit and round the name of the round loaded on it when it fired (Backpack:SetRound), so a script can tell a fire arrow from a plain one; both nil for a hit that was not a weapon's, round nil for a weapon with none loaded. region is "Head" for a shot or swing that landed on the top of the NPC's capsule (its only hitbox) and "Body" for the rest, and bone is nil (both script API 1.113); a blast, a car or a script's hit has no region. Not fired for a hit a held guard blocked, a hit NPCs:OnDamaging blocked, or Health set directly. (server only) */
	readonly damaged: Signal<[npc: NPC, amount: number, damageType: string, attacker: Player | undefined, weapon: string | undefined, round: string | undefined, bone: string | undefined, region: string | undefined]>;
	/** The NPC died: its health reached 0. killer is the player whose damage finished it (a weapon, or TakeDamage with a source); nil for Kill, Health set to 0, or damage nobody is credited with. A dead NPC stops, falls limp (or plays the clip a Died handler starts with PlayClip or PlayAssetClip, holding its last frame) and stays where it fell, still counting toward the 100, until Respawn or Destroy. Fires on the server only. (server only) */
	readonly died: Signal<[npc: NPC, killer: Player | undefined]>;
	/** A drive DriveTo or DriveAlong started ended: result is "arrived" when the car stopped within ArriveRadius of the last point, "stuck" when it could not get further (it reversed and tried again, then gave up), or "canceled" (StopDriving, a new drive, ExitVehicle, the NPC dying or being destroyed, or the car going away). Fires on the server only, once per drive. (server only) */
	readonly driveFinished: Signal<[result: string]>;
	/** The NPC's feet went into water (WaterDepth past 2 cm): it walked, fell or was thrown in. It fires again only after LeftWater. The NPC starts watching the water once a script first uses one of its four water signals, a few times a second, so an NPC that is already in the water then fires nothing until it leaves; read WaterDepth for where it is now. In a car's seat (DriveTo) the NPC counts as out of the water, and a dead NPC reports nothing. Fires on the server only. (server only) */
	readonly enteredWater: Signal<[npc: NPC]>;
	/** The NPC's health changed: damage, healing, Health or MaxHealth set, or a respawn's refill. Fires on the server only. (server only) */
	readonly healthChanged: Signal<[npc: NPC, old: number, new: number]>;
	/** The NPC's feet came out of the water after EnteredWater (WaterDepth back to 0). Fires on the server only. (server only) */
	readonly leftWater: Signal<[npc: NPC]>;
	/** A MoveTo walk ended: success is true when the NPC arrived, false when it could not get there. Fires on the server only, once per walk; a walk replaced by another MoveTo, ended by Stop or Destroy, or by the NPC starting to attack (watch TargetChanged), never fires. (server only) */
	readonly moveCompleted: Signal<[success: boolean]>;
	/** The NPC's head came back out of the water after WentUnderwater, or it left the water while under. Always before LeftWater. Fires on the server only. (server only) */
	readonly surfaced: Signal<[npc: NPC]>;
	/** The NPC's attack target changed: Attack started, its aggro range picked someone, or the target died, left or was cleared. entity and player describe the new target as Raycast results do (player only when it is a player), and are both nil when the NPC no longer has one. Fires on the server only. (server only) */
	readonly targetChanged: Signal<[npc: NPC, entity: Entity | undefined, player: Player | undefined]>;
	/** The water closed over the NPC's head (IsUnderwater turned true). Always after EnteredWater. Fires on the server only. (server only) */
	readonly wentUnderwater: Signal<[npc: NPC]>;
	/** 1.115. Hurt everything inside a shape placed on the NPC, right now, once each: a tail sweep, a frontal arc, a slam. Call it when the swing lands, for example from a task.delay timed to the clip. The shape follows the NPC's position and facing: Shape is "sphere" (Radius, 10 to 5000 cm, 200 by default), "box" (Size, a Vector3 of its full length forward (X), width (Y) and height (Z), 10 to 10000 cm each, turned with the NPC) or "cone" (Range, its length, and Angle, its full opening in degrees, 1 to 360, opening along the way the NPC faces; 300 cm and 90 by default; "arc" means the same). Offset moves the shape in the NPC's own space (X forward, Y right, Z up, up to 5000 cm). Damage (10 by default) and DamageType ("Melee" by default) go through the same path as Attack, so Armor, Shield, friendly fire, dimensions and the Damaged and Died signals apply, and the NPC is the attacker (a kill credits nobody). Each target is hit once per call; the NPC itself is never hit. Impulse (cm/s, 0 to 5000, none by default) throws props and characters away from the NPC (a player is only launched, or knocked down with Ragdoll), and Ragdoll (with RagdollSeconds) knocks a player down. LineOfSight (true by default, as Explosions:Create's) keeps a target behind a wall or a hill from being hit: the shape's centre has to see its nearest point or its middle; pass false for a hit that goes through walls. Returns the Entities it hit, nearest first, at most 64; Attacked fires for each. Fails for a dead NPC. Example: boss:AreaAttack({Shape = "cone", Range = 500, Angle = 120, Damage = 35, Impulse = 800, Ragdoll = true}) (server only) */
	areaAttack(options: { shape: string; radius?: number | undefined; size?: Vector3 | undefined; range?: number | undefined; angle?: number | undefined; offset?: Vector3 | undefined; damage?: number | undefined; damageType?: string | undefined; impulse?: number | undefined; ragdoll?: boolean | undefined; ragdollSeconds?: number | undefined; lineOfSight?: boolean | undefined }): (Entity)[];
	/** Make target the NPC's enemy: it walks up to it and hurts it every Interval until it dies, goes away or you call ClearTarget. TargetChanged fires now, and Attacked fires at every swing or shot. It replaces whatever the NPC was doing. Melee by default: options Range (how close it gets before it swings, centimeters, 150 by default; 50 to 500), Damage (10 by default), DamageType ("Melee" by default) and Interval (seconds between swings, 1 by default; 0.1 to 60). The damage goes through the weapons' path, so armor, shield and the Damaged and Died signals apply to a player it hits; a kill credits nobody (the NPC is not a player), and friendly fire does not protect against an NPC. Chase (true by default): false makes it stand still and attack only what comes into Range. Give Projectile (the options of Projectiles:Fire, minus Position, Velocity, Target and Attacker) to make it a ranged attacker: it stops within Range (2000 by default, up to 5000) with a clear line to the target and fires that projectile at it, aimed for gravity, every Interval; Damage and DamageType then come from the projectile. Once a player target dies the NPC stops and TargetChanged fires with no target; attack them again after they respawn, or let SetAggroRange do it. An NPC wearing a Custom avatar plays its next attack clip for each swing and the hit lands at the clip's impact marker (at the start when it has none): Clip = 2 always plays its second attack clip, Clip = "attack:0" or an extra's name plays that clip, Clip = false plays none. Example: zombie:Attack(player, {Damage = 15, Interval = 1.2}) or turret:Attack(player, {Range = 3000, Interval = 0.5, Projectile = {Speed = 4000, Damage = 8, Look = "Ball"}}) (server only) */
	attack(target: Entity | Player | NPC, options?: { range?: number | undefined; damage?: number | undefined; damageType?: string | undefined; interval?: number | undefined; chase?: boolean | undefined; clip?: number | string | boolean | undefined; projectile?: { speed?: number | undefined; gravityScale?: number | undefined; lifetime?: number | undefined; look?: string | undefined; color?: string | undefined; scale?: number | undefined; rotation?: Vector3 | undefined; spin?: Vector3 | undefined; damage?: number | undefined; damageType?: string | undefined; explosion?: { radius?: number | undefined; damage?: number | undefined; innerRadius?: number | undefined; falloff?: number | undefined; damageType?: string | undefined; impulse?: number | undefined; ragdoll?: boolean | undefined; ragdollSeconds?: number | undefined; lineOfSight?: boolean | undefined; effect?: string | undefined; sound?: boolean | undefined } | undefined; explodeOnExpire?: boolean | undefined; tag?: string | undefined } | undefined }): void;
	/** Call the NPC off: it stops attacking or following and stands where it is, and TargetChanged fires with no target. Returns false when it had nothing to stop. An aggro range (SetAggroRange) stays on and may pick a new target. (server only) */
	clearTarget(): boolean;
	/** Remove the NPC for everyone. Its walk ends without MoveCompleted, and it no longer counts toward the 100. (server only) */
	destroy(): void;
	/** As DriveTo, through points in order (one to 64 positions): the car drives each leg in turn, passing the points on the way without stopping, and ends at the last, which is where it arrives. ArriveRadius is the last point's radius. (server only) */
	driveAlong(vehicle: Entity, points: (Vector3)[], options?: { maxSpeed?: number | undefined; arriveRadius?: number | undefined } | undefined): void;
	/** Put the NPC in the driver's seat of vehicle and drive it to position: the NPC sits in the car for every player, which drives straight at the point, and DriveFinished fires when the drive ends. The NPC must be alive and within 4.5 m of the car with a clear line to the seat; it is the car's driver, so no player gets the Drive prompt or can take the seat, and the car errors if it already has a driver or the NPC is driving another car (StopDriving or ExitVehicle first). It replaces a drive the NPC is on in the same car (that one finishes as "canceled"). options: MaxSpeed (centimeters per second, 1400 by default, about 50 km/h; clamped to 100..3000) and ArriveRadius (centimeters, 600 by default; clamped to 100..5000). The NPC drives straight at the point over open ground: there are no roads to follow, and it does not steer round walls (a car that can't get on reverses and tries again, then gives up as "stuck"). Cars and trucks only, not motorcycles or aircraft. Arrived, the NPC stays in the seat with the car braked until ExitVehicle. (server only) */
	driveTo(vehicle: Entity, position: Vector3, options?: { maxSpeed?: number | undefined; arriveRadius?: number | undefined } | undefined): void;
	/** Get the NPC out of the car it is driving, standing beside it, and free the seat. A drive in progress ends as "canceled". Returns false when the NPC is not in a car, the car is still moving faster than a walk (3 m/s; StopDriving, then try again once it has stopped) or there is nowhere to stand beside it. (server only) */
	exitVehicle(): boolean;
	/** Walk after target and keep about distance (centimeters) away from it, 200 by default; 50 to 5000. The NPC follows a player through respawns, going where they go as the server's navigation mesh allows, and stands still once it is close enough. It replaces whatever the NPC was doing (a MoveTo, an earlier Follow or an Attack) and carries on until StopFollowing, ClearTarget, a MoveTo, or the NPC or the target going away; a MoveTo you give it yourself takes over and ends the follow. The walk does not fire MoveCompleted. Example: guard:Follow(player, 300) (server only) */
	follow(target: Entity | Player | NPC, distance?: number | undefined): void;
	/** The NPC as an Entity: what a raycast that hits it reports. Tag it or give it attributes like any entity. (server only) */
	getEntity(): Entity;
	/** Raise the NPC's health by amount, up to MaxHealth. Never brings a dead NPC back (use Respawn). Returns false when the NPC is dead or already at full health. (server only) */
	heal(amount: number): boolean;
	/** Kill the NPC outright: Died fires with no killer. Returns false when it is already dead. (server only) */
	kill(): boolean;
	/** Walk to position along the ground, around walls and obstacles, replacing any walk in progress. Returns false at once when position is more than 500 m away or the NPC is dead; otherwise true, and MoveCompleted fires when the walk ends: true when the NPC arrived, false when there is no way there (no walkable ground, a blocked or too long path). The first walk in a place waits for its navigation to build, which can take a few seconds. (server only) */
	moveTo(position: Vector3): boolean;
	/** Play one of the place's AnimClip assets on the NPC, starting now, on every player's screen and in step, players who join later included. params: Loop (false by default: the clip plays once and the NPC goes back to walking and standing on its own; true keeps it playing until StopClip or the next PlayClip), PlayRate (clip seconds per second, 1 by default, clamped to 0..10) and StartOffset (seconds into the clip to start at, 0 by default, clamped to 0..3600). The clip must be authored on the skeleton of the NPC's body (the avatars' MetaHuman body). Errors when the id is not an AnimClip in the place's assets or, where the server draws the NPC, the clip is on another skeleton; a dedicated server never loads clips, so it cannot check the skeleton: there a clip on another skeleton shows on each player's screen as the NPC walking and standing on its own instead, with no error for the script. (server only) */
	playAssetClip(clipAssetId: string, params?: { loop?: boolean | undefined; playRate?: number | undefined; startOffset?: number | undefined } | undefined): void;
	/** Play one of the NPC clips on every player's screen: "walk", "idle", "turn_left" or "turn_right" (on an NPC wearing a Custom avatar any of its own clips instead: a slot name such as "roar" or "attack", one of a slot's clips as "attack:2" counting from 0, or an extra's name; walk, idle, turn_left and turn_right are its slots of those names), or (script API 1.23) one of the place's AnimClip asset ids at normal speed (PlayAssetClip also sets its speed and start). It plays once and the NPC goes back to walking and standing on its own, or with loop true keeps playing until StopClip or the next PlayClip. Players who join later see it too. A clip on another skeleton than the NPC's body can't be checked on a dedicated server, which never loads clips; each player's screen then shows the NPC walking and standing on its own instead. (server only) */
	playClip(clip: string, loop?: boolean | undefined): void;
	/** Bring the NPC back with full health, dead or alive: standing at position (its feet) when given, otherwise where NPCs:Spawn first put it. Its clip stops, and a walk in progress ends without MoveCompleted. Returns false when it could not be put there. (server only) */
	respawn(position?: Vector3 | undefined): boolean;
	/** Let the NPC pick its own enemies: whenever it has no target and a living player comes within range (centimeters, up to 5000) it attacks the nearest one, as if you had called Attack with options (the same table as Attack's). 0 turns it off. It looks a few times a second, a ranged attacker ignores players it has no clear line to, and an NPC drops a target that gets more than twice range away. Players only; attack other NPCs with Attack. Example: zombie:SetAggroRange(1500, {Damage = 12}) (server only) */
	setAggroRange(range: number, options?: { range?: number | undefined; damage?: number | undefined; damageType?: string | undefined; interval?: number | undefined; chase?: boolean | undefined; clip?: number | string | boolean | undefined; projectile?: { speed?: number | undefined; gravityScale?: number | undefined; lifetime?: number | undefined; look?: string | undefined; color?: string | undefined; scale?: number | undefined; rotation?: Vector3 | undefined; spin?: Vector3 | undefined; damage?: number | undefined; damageType?: string | undefined; explosion?: { radius?: number | undefined; damage?: number | undefined; innerRadius?: number | undefined; falloff?: number | undefined; damageType?: string | undefined; impulse?: number | undefined; ragdoll?: boolean | undefined; ragdollSeconds?: number | undefined; lineOfSight?: boolean | undefined; effect?: string | undefined; sound?: boolean | undefined } | undefined; explodeOnExpire?: boolean | undefined; tag?: string | undefined } | undefined }): void;
	/** Hold the NPC to a side-scrolling path, as a player in the "SideScroll" play style is held: it can walk, climb and fall, but stays on the vertical plane through the path's current segment, so it moves along the path and never off its line, and it follows the path round its corners. This is a plane lock only: the NPC walks, attacks and plays clips as it did, and a MoveTo to a point off the path's line cannot get there and may end with success false. path is 2 to 64 positions joined by straight segments, flat (each Z is ignored) with every segment at least 50 cm long, the same rule as the play style's Path. An NPC that is off the path is pulled onto it at about 10 m a second. Pass nil to free it. Example: npc:SetSideScrollPath({Vector3.new(0, 0, 0), Vector3.new(3000, 0, 0), Vector3.new(3000, 2000, 0)}) (server only) */
	setSideScrollPath(path?: (Vector3)[] | undefined): void;
	/** Stop walking where the NPC is. The walk it abandons never fires MoveCompleted. (server only) */
	stop(): void;
	/** End the clip PlayClip started: the NPC walks and stands on its own again. (server only) */
	stopClip(): void;
	/** End the drive the NPC is on: the car brakes to a stop with the NPC still in the seat, and DriveFinished fires with "canceled". Does nothing when the NPC is not driving. (server only) */
	stopDriving(): void;
	/** End the follow Follow started: the NPC stops where it is. Returns false when the NPC was not following. An Attack is ended with ClearTarget. (server only) */
	stopFollowing(): boolean;
	/** Hurt the NPC through the same path weapons use, so Armor, then Shield, then health apply. source is the player to credit: if this hit kills, Died names them as the killer. 1.115: damageType tags the hit for Damaged ("Generic" when left out); use a built-in such as "Bullet", "Melee", "Explosion", "Fall", "Vehicle", "Area", "Magic" or "Drown", or any word of your own up to 32 characters, such as "Poison". Returns false when the NPC is already dead or nothing got through (the damage was refused, or Armor was 100). (server only) */
	takeDamage(amount: number, source?: Player | undefined, damageType?: string | undefined): boolean;
}

/** A named store of whole-number values for this place, read back sorted: a leaderboard. Get one with DataStore:GetOrderedDataStore (server only). Every method returns a Signal that fires once with a result table {ok, error?, ...}: call :Wait() on it straight away, or :Once(handler). */
interface OrderedDataStore {
	/** Read key's value: the result's value, nil when the store has no such key. (server only) */
	getAsync(key: string): Signal<[{ ok: boolean; error?: string | undefined; value?: number | undefined }]>;
	/** One page of the store in value order, highest first (lowest first when ascending): the result's entries is a list of {key, value}, up to pageSize (default 50, at most 100), ties in key order. Pass the result's nextCursor back, with the same ascending, for the next page; it is nil on the last one. (server only) */
	getSortedAsync(ascending: boolean, pageSize?: number | undefined, cursor?: string | undefined): Signal<[{ ok: boolean; error?: string | undefined; entries?: ({ key: string; value: number })[] | undefined; nextCursor?: string | undefined }]>;
	/** Add delta (default 1; may be negative) to key's value, a new key starting from 0. One step on the backend, so no server's increment is lost to another's. The result's value is the new total. (server only) */
	incrementAsync(key: string, delta?: number | undefined): Signal<[{ ok: boolean; error?: string | undefined; value?: number | undefined }]>;
	/** Delete key from the store. Removing a key the store doesn't have succeeds. (server only) */
	removeAsync(key: string): Signal<[{ ok: boolean; error?: string | undefined }]>;
	/** Store a whole number (up to 2^53 - 1 either way) under key. The result's value is what was stored. (server only) */
	setAsync(key: string, value: number): Signal<[{ ok: boolean; error?: string | undefined; value?: number | undefined }]>;
}

/** One sound Sounds:Play started. A server script's handle reaches every player who hears the sound. */
interface SoundHandle {
	/** Whether the sound is still playing (or still downloading, to play when it arrives). False once it is stopped, or a one-shot has finished. A dedicated server never downloads sounds, so there a one-shot counts as playing for up to a minute unless it is stopped. */
	isPlaying(): boolean;
	/** Change the sound's volume, 0 to 2. From a server script, players hear the change within a tenth of a second. */
	setVolume(volume: number): void;
	/** Stop the sound, fading it out over fadeOut seconds (0, the default, stops it at once). Stopping a sound that has already finished does nothing. */
	stop(fadeOut?: number | undefined): void;
}

/** A UI document from the place's UI/ folder, open on the local player's screen (UI:OpenDocument). It belongs to the script that opened it and closes when that script stops. */
interface UiDocument {
	/** True until the document closes: your Close, Esc or Start on a modal document, a budget it went over, or its script stopping. (client only) */
	readonly isOpen: boolean;
	/** The document closed by itself: reason is "back" (the player pressed Esc, or Start on a pad, on a modal document: a document cannot refuse it), "load failed" (its markup or styles could not load), or the budget it went over ("element budget" or "layout time"). Never fires for your own Close, or when your script stops or the place unloads. (client only) */
	readonly closed: Signal<[reason: string]>;
	/** The document called emit(name, ...) from a data-event-* attribute; args holds the values it passed. Example: shop.Event:Connect(function(name, args) if name == "buy" then buy(args[1]) end end) (client only) */
	readonly event: Signal<[name: string, args: (any)[]]>;
	/** Close the document. Closed does not fire for your own Close, and closing twice is fine. Example: shop:Close() (client only) */
	close(): void;
	/** Set a value the document shows through {{key}}, data-for, data-if and data-attr-*: a number, string, boolean, Vector3 (read as .x, .y and .z), or a table of them. An entity, a player or any other object reference is refused: send its fields instead. The key is a name of letters, digits and _ (up to 64). After the document closes it still checks the key and value, then does nothing. Example: shop:SetData("coins", 120) (client only) */
	setData(key: string, value: any): void;
	/** Switch how the document takes input: "modal", "overlay" or "hud" (see UI:OpenDocument). Does nothing once it has closed. Example: shop:SetMode("hud") (client only) */
	setMode(mode: string): void;
}

/** One node in a script's retained UI tree, mounted into the local player's HUD. */
interface UiNode {
	/** This node's id, stable for its lifetime. */
	readonly id: number;
	/** This node's current text, after any SetLocalizedText resolution. */
	readonly text: string;
	/** This node was activated: a mouse click, Enter, Space, or a focused gamepad Accept on a button, toggle or prompt. Only reaches handlers connected by the script that created this node -- nothing else ever holds its handle. (client only) */
	readonly activated: Signal<[id: number, action: string]>;
	/** Make this top-level node float over an entity, a player or an NPC in the world, on this player's screen only: a nameplate, a health bar, a marker. Build the node and its children as usual, then attach the top one; it stops being part of the screen's layout and follows the target, bottom-center on the point above it. It is only drawn, never clicked. Attaching it again changes the options. Returns false if the node is not a top-level node of this script (call SetParent(nil) first) or the script already has 32 nodes floating; the nodes still count toward the node budget (256). If the target is destroyed, or a player has no character, the node hides. options: Bone (a bone or socket of the target's skeletal mesh, such as "head"; without it, or when the target has no such bone, the node sits over the top of the target), Offset (a Vector3 in centimeters, in world axes, added to that point, such as Vector3.new(0, 0, 30)), ScreenOffsetX and ScreenOffsetY (pixels, x right and y down), MaxDistance (centimeters from the camera, default 3000, at most 50000: farther is hidden), FadeDistance (centimeters: it fades out over the last FadeDistance before MaxDistance; default 0 cuts off at MaxDistance), HideWhenOccluded (hide while world geometry is between the camera and the point; one cheap check a tenth of a second; default false: it draws over everything), HideForSelf (hide when the target is the local player's own character, for a nameplate you do not want over yourself), ScaleWithDistance (default false: constant size on screen; true makes it smaller with distance), MinScale and MaxScale (0.05 to 4, defaults 0.4 and 1; the limits when it scales), ScaleDistance (centimeters where it draws at scale 1, default 1000), OffScreen ("Hide", the default, or "Clamp" to keep it on the edge of the screen pointing towards the target, for a marker). Example: nameplate:AttachToWorld(player, {Bone = "head", Offset = Vector3.new(0, 0, 30), MaxDistance = 2500, FadeDistance = 500, HideForSelf = true}) (client only) */
	attachToWorld(target: Entity | Player | NPC, options?: { bone?: string | undefined; offset?: Vector3 | undefined; screenOffsetX?: number | undefined; screenOffsetY?: number | undefined; maxDistance?: number | undefined; fadeDistance?: number | undefined; hideWhenOccluded?: boolean | undefined; hideForSelf?: boolean | undefined; scaleWithDistance?: boolean | undefined; minScale?: number | undefined; maxScale?: number | undefined; scaleDistance?: number | undefined; offScreen?: string | undefined }): boolean;
	/** Remove this node and every descendant. (client only) */
	destroy(): void;
	/** Stop floating this node: it goes back to the screen's layout, as a top-level node. Returns false if it was not attached. Destroy the node instead to remove it altogether. (client only) */
	detachFromWorld(): boolean;
	/** Name the action this node's Activated carries when it is clicked, tapped or confirmed. Optional on a Button or Toggle (Activated then carries ""); a Prompt needs one. (client only) */
	setAction(action: string): boolean;
	/** Attach caption text shown underneath this node when the player has captions on. (client only) */
	setCaption(caption: string): boolean;
	/** Enable or disable this node (a disabled button/toggle/prompt cannot be activated). (client only) */
	setEnabled(enabled: boolean): boolean;
	/** Set an image node's asset (an "ast_" id from the place's asset library). (client only) */
	setImage(assetId: string): boolean;
	/** Look up key in the place's localization table for the player's locale (falling back through the language, then the place's default locale, then fallback or key itself) and set it as this node's text. (client only) */
	setLocalizedText(key: string, fallback?: string | undefined): boolean;
	/** Reparent this node (nil detaches it back to the root). Refuses a cycle or a node from another script. (client only) */
	setParent(parent?: UiNode | undefined): boolean;
	/** Describe this node for screen readers and controller focus order: "none", "heading", "label", "button", "checkbox", "image", "list-container", "list-item", "dialog" or "status". (client only) */
	setSemantics(role: string, label?: string | undefined, hint?: string | undefined, focusOrder?: number | undefined): boolean;
	/** Replace this node's style: width, height, columns, font-size (numbers; the screen keeps them in range); grow (0-100, share of the parent's spare height), gap (0-256, space between children), padding (0-256, space inside the node), opacity (0-1), align ("start", "center", "end" or "stretch", within the parent). Returns false for an unknown key or an out-of-range value; a non-finite number is an error. (client only) */
	setStyle(style?: Record<string, boolean | number | string> | undefined): boolean;
	/** Set this node's literal text. (client only) */
	setText(text: string): boolean;
	/** Show or hide this node (and its subtree). (client only) */
	setVisible(visible: boolean): boolean;
}

/** The place's block world: read its blocks anywhere, change them (server), and hear players build. Block coordinates are whole blocks (x, y, z with z up, as every position), from the world's lowest corner. */
interface VoxelWorld {
	/** Smooth worlds: one brush stroke, as a player's but with no checks: tool "dig", "fill", "flatten", "smooth" or "paint", a sphere at position (cm) of radius 50 to 800 cm. options: Strength 1 to 100 (default 50), Material (fill and paint need it; new ground takes it), PlaneZ (flatten's floor height in cm; default the position's). Every player gets the stroke (about 21 bytes). Returns the voxels changed; OnTerrainEdited follows. (server only) */
	brush(tool: string, position: Vector3, radius: number, options?: { strength?: number | undefined; material?: string | undefined; planeZ?: number | undefined }): number;
	/** Removes the ring PreviewBrush drew. (client only) */
	clearBrushPreview(): void;
	/** Removes the outline HighlightBlock drew. (client only) */
	clearHighlight(): void;
	/** How many blocks of a type are in a box (corners in blocks, inclusive; at most 1,048,576 blocks). On a smooth world: the solid voxels of that material (density above 0), or the empty ones for "air". */
	countBlocks(min: Vector3, max: Vector3, name: string): number;
	/** Smooth worlds: takes ground away in a sphere (Brush("dig", ...)). Returns the voxels changed. (server only) */
	dig(position: Vector3, radius: number, options?: { strength?: number | undefined }): number;
	/** Breaks (nil or "air") or places a block for a player, as if they did it with Mantle's own tools: the rate limit (20 a second, always), the edit rules (SetEditRules: by default reach 6 m from their eyes, line of sight, a placed block touching another), the block rules and OnBlockPlacing / OnBlockBreaking all apply. For your own build tool: the player's client raycasts (VoxelWorld:Raycast from the camera), sends a Remote, and the server calls this. Returns "applied" or why not: "same", "closed", "rate", "outside", "unknown_type", "nothing_to_break", "unbreakable", "occupied", "floating", "out_of_reach", "blocked", "canceled", "no_player". (server only) */
	editAsPlayer(player: Player, x: number, y: number, z: number, name?: string | undefined): string;
	/** Sets every block of a shape to a type (nil or "air" empties it) and returns how many changed. A shape is {Box = {min, max}}, {Sphere = {center, radius}} or {Line = {from, to, radius}}, in blocks; at most 262,144 blocks a call. Raises one OnBlocksChanged. (server only) */
	fill(shape: { box?: (Vector3)[] | undefined; sphere?: (any)[] | undefined; line?: (any)[] | undefined }, name?: string | undefined): number;
	/** Where the blocks of a type are in a box (corners in blocks, inclusive; at most 1,048,576 blocks), up to limit (default and at most 1,024). On a smooth world: the solid voxels of that material, as CountBlocks counts them. */
	findBlocks(min: Vector3, max: Vector3, name: string, limit?: number | undefined): (Vector3)[];
	/** Smooth worlds: pulls the ground in a sphere toward a level floor at options.PlaneZ (cm; default the position's height). New ground takes options.Material, or its neighbor's. Returns the voxels changed. (server only) */
	flatten(position: Vector3, radius: number, options?: { strength?: number | undefined; material?: string | undefined; planeZ?: number | undefined }): number;
	/** The block type's name at (x, y, z), "air" for empty, nil outside the world. */
	getBlock(x: number, y: number, z: number): string | undefined;
	/** The block type's name at a world position (cm), "air" for empty, nil outside the world. */
	getBlockAt(position: Vector3): string | undefined;
	/** Smooth worlds: the density at voxel (x, y, z), -127 to 127: solid above 0, the surface where it crosses 0. Nil outside the world. */
	getDensity(x: number, y: number, z: number): number | undefined;
	/** The rules a player's edit must pass in this world (see SetEditRules): Reach in cm, LineOfSight and MustTouch. On a client these are the rules the server last sent, so your own tool can aim and highlight by the same reach. */
	getEditRules(): { reach: number; lineOfSight: boolean; mustTouch: boolean };
	/** "blocky" (cubes) or "smooth" (ground you dig). */
	getLook(): string;
	/** Smooth worlds: the material at voxel (x, y, z), "air" where the ground is empty, nil outside the world. */
	getMaterial(x: number, y: number, z: number): string | undefined;
	/** The world's size in blocks. */
	getSize(): Vector3;
	/** A block type as the place file defines it: Hardness (seconds to break by hand, -1 unbreakable), Solid, Liquid, Light (0 to 15), Render ("opaque", "cutout", "translucent"), Surface, Tags and Drops (the creator's own id; no engine meaning). */
	getTypeInfo(name: string): { hardness: number; solid: boolean; liquid: boolean; light: number; render: string; surface: string; tags: (string)[]; drops?: string | undefined };
	/** Every block type's name, in the place file's order (not "air"). */
	getTypes(): (string)[];
	/** Outlines one block on this player's screen (the outline Mantle's own tools draw), for your own build tool. One at a time. (client only) */
	highlightBlock(x: number, y: number, z: number): void;
	/** Whether anything in the box (corners in blocks) may differ from the world the place was published with (whole 16-block sections are compared). (server only) */
	isEdited(min: Vector3, max: Vector3): boolean;
	/** Whether this machine holds every block of the box (corners in blocks, inclusive). The server and players hold the whole world once its own blocks are in (a moment after the place starts; before that it reads as air). On the server of a world a script generates, a box is loaded once the generator has had every section touching it, as WhenLoaded waits for. */
	isLoaded(min: Vector3, max: Vector3): boolean;
	/** Called before a player's broken block goes, on the spot (the handler may not wait). Return false to keep the block. (server only) */
	onBlockBreaking(handler: (info: { source: { player?: Player | undefined; script: boolean }; coordinates: Vector3; block: string }) => boolean | undefined): Connection;
	/** A player broke a block (Block is what it was). (server only) */
	onBlockBroken(handler: (info: { source: { player?: Player | undefined; script: boolean }; coordinates: Vector3; block: string }) => void): Connection;
	/** Any single block changed, by a player or a script's SetBlock (a Fill or Replace raises OnBlocksChanged instead). At most 1,024 a tick; past that the tick's other changes come as one OnBlocksChanged. (server only) */
	onBlockChanged(handler: (info: { source: { player?: Player | undefined; script: boolean }; coordinates: Vector3; block: string; old: string; new: string }) => void): Connection;
	/** A player placed a block. (server only) */
	onBlockPlaced(handler: (info: { source: { player?: Player | undefined; script: boolean }; coordinates: Vector3; block: string }) => void): Connection;
	/** Called before a player's placed block goes in, on the spot (the handler may not wait). Return false to refuse it: the player sees it put right. Not raised for a script's own SetBlock or Fill. (server only) */
	onBlockPlacing(handler: (info: { source: { player?: Player | undefined; script: boolean }; coordinates: Vector3; block: string }) => boolean | undefined): Connection;
	/** Many blocks changed at once (a Fill or Replace, or more single changes in a tick than OnBlockChanged raises). (server only) */
	onBlocksChanged(handler: (info: { source: { player?: Player | undefined; script: boolean }; min: Vector3; max: Vector3; count: number }) => void): Connection;
	/** Generates the world from a script: the handler is called once for every 16 x 16 x 16 section (nearest players first, a few a tick), on the spot (it may not wait), with the section's corners in blocks and a writer that sets its blocks. Use the same seed for the same world. Every player sees what it wrote. Sections someone already changed are left alone. (server only) */
	onGenerateSection(handler: (section: { min: Vector3; max: Vector3 }, writer: VoxelWriter) => void): Connection;
	/** Smooth worlds: a brush stroke changed the ground, a player's or a script's. (server only) */
	onTerrainEdited(handler: (info: { source: { player?: Player | undefined; script: boolean }; tool: string; position: Vector3; radius: number; strength: number; material?: string | undefined }) => void): Connection;
	/** Smooth worlds: called before a player's brush stroke goes in, on the spot (the handler may not wait). Return false to refuse it. Not raised for a script's own brushes. (server only) */
	onTerrainEditing(handler: (info: { source: { player?: Player | undefined; script: boolean }; tool: string; position: Vector3; radius: number; strength: number; material?: string | undefined }) => boolean | undefined): Connection;
	/** Smooth worlds: changes the ground's material in a sphere, not its shape (stronger reaches nearer the edge). Returns the voxels changed. To add ground, use Brush("fill", position, radius, {Material = ...}). (server only) */
	paint(position: Vector3, radius: number, options: { material: string; strength?: number | undefined }): number;
	/** Smooth worlds: draws the brush ring Mantle's own tools draw, on this player's screen only, for your own terrain tool. One at a time. (client only) */
	previewBrush(position: Vector3, radius: number): void;
	/** Walks the blocks from origin (cm) along direction to the first block within MaxDistance (default 10,000 cm, at most 51,200). It reads blocks, not physics, so it works at any distance. Liquids are passed through unless IgnoreLiquid is false. On a smooth world it finds the ground's surface: {Material, Position, Normal, Distance}. */
	raycast(origin: Vector3, direction: Vector3, params?: { maxDistance?: number | undefined; ignoreLiquid?: boolean | undefined }): { block?: string | undefined; material?: string | undefined; position: Vector3; normal: Vector3; coordinates?: Vector3 | undefined; distance: number } | undefined;
	/** Like Fill, but changes only the blocks of type from. Returns how many changed. On a smooth world it changes the voxels of material from (solid ones; "air" for empty ones) into full voxels of to. (server only) */
	replace(shape: { box?: (Vector3)[] | undefined; sphere?: (any)[] | undefined; line?: (any)[] | undefined }, from: string, to?: string | undefined): number;
	/** Sets one block (nil or "air" empties it). True when it changed. Every player sees it; OnBlockChanged follows (not the cancelable OnBlockPlacing/OnBlockBreaking, which are for players' edits). (server only) */
	setBlock(x: number, y: number, z: number, name?: string | undefined): boolean;
	/** Turns Mantle's built-in build tools on or off for one player, or for everyone now and later (no player). They are off unless a script turns them on: Z toggles build mode, hold left mouse breaks, right mouse places, 1-9 and the wheel pick a hotbar slot, I opens a block picker. A game that makes its own tools leaves them off. (server only) */
	setBuiltInTools(enabled: boolean, player?: Player | undefined): void;
	/** Sets the rules a player's edit must pass in this world: Mantle's own tools and EditAsPlayer both. Reach is how far from the player's eyes they can build, in cm (default 600, so 6 m; 1 to 10,000, which is 100 m; a larger number is cut to 10,000). LineOfSight (default true) refuses an edit with a block or ground in the way. MustTouch (default true) makes a placed block touch another solid block (blocky worlds); false lets blocks be placed in mid-air. Leave a field out to keep its current value. Errors on an unknown field, a Reach that is not a positive number, or a flag that is not true or false. The limit of 20 edits a second per player stays in the engine as an anti-abuse cap and cannot be changed. OnBlockPlacing / OnBlockBreaking still decide each edit. Mantle's own tools aim by the same reach. (server only) */
	setEditRules(rules: { reach?: number | undefined; lineOfSight?: boolean | undefined; mustTouch?: boolean | undefined }): void;
	/** Smooth worlds: sets one voxel's material and density (-127 to 127). At or below 0 it is empty and keeps no material. True when it changed. (server only) */
	setVoxel(x: number, y: number, z: number, material: string | undefined, density: number): boolean;
	/** Smooth worlds: rounds off the ground in a sphere (each voxel moves toward its neighbors' average). Returns the voxels changed. (server only) */
	smooth(position: Vector3, radius: number, options?: { strength?: number | undefined }): number;
	/** The world height (cm) of the top of the highest solid block in column (x, y), or nil when the column is empty. On a smooth world: the top of the highest solid voxel (density above 0), within a voxel (50 cm) of the drawn surface; Raycast finds the surface itself. */
	surfaceHeight(x: number, y: number): number | undefined;
	/** The world position (cm) of a block's (on a smooth world, a voxel's) middle. */
	voxelToWorld(x: number, y: number, z: number): Vector3;
	/** Calls callback once, when this machine holds every block of the box (corners in blocks, voxels on a smooth world, inclusive): use it to place a player once there is ground, instead of polling IsLoaded. Already loaded: it runs on the next frame. On the server of a world a script generates (OnGenerateSection), it also waits for the generator to have had every section touching the box (connect the generator before WhenLoaded is called: a box answered while the world had none is not held back by one connected later); a player's machine waits only for the world's own blocks (generated ones follow from the server like any edit). Blocks outside the world count as loaded. If the VoxelWorld is removed first, callback gets false; otherwise true. Disconnect the Connection to cancel. Example: world:WhenLoaded(Vector3.new(0, 0, 0), Vector3.new(15, 15, 63), function(loaded) if loaded then player:Spawn(spawnPoint) end end) */
	whenLoaded(min: Vector3, max: Vector3, callback: (loaded: boolean) => void): Connection;
	/** The block coordinates holding a world position (cm). */
	worldToVoxel(position: Vector3): Vector3;
}

/** Writes one section's blocks inside an OnGenerateSection handler (block coordinates; writes outside the section are ignored). */
interface VoxelWriter {
	/** Smooth worlds: one brush stroke on the section being made, the same as VoxelWorld:Brush (tool "dig", "fill", "flatten", "smooth" or "paint", a sphere at position in cm of radius 50 to 800 cm, the same options) but clipped to the section, for craters, hills and level pads as the ground is made. Run it after the section's SetVoxel calls: it works on what they wrote. Voxels past the section's edge read as the nearest one inside it, so call it in every section the sphere reaches (the same call is fine: each clips to its own). Nothing goes over the wire and no event is raised. Returns the section's voxels changed. (server only) */
	brush(tool: string, position: Vector3, radius: number, options?: { strength?: number | undefined; material?: string | undefined; planeZ?: number | undefined }): number;
	/** Sets every block of a box (corners in blocks, inclusive), clipped to the section. (server only) */
	fillBox(min: Vector3, max: Vector3, name?: string | undefined): void;
	/** Sets the blocks of column (x, y) from fromZ to toZ (inclusive), clipped to the section: a terrain generator's usual call. (server only) */
	fillColumn(x: number, y: number, fromZ: number, toZ: number, name?: string | undefined): void;
	/** Sets one block of the section. (server only) */
	setBlock(x: number, y: number, z: number, name?: string | undefined): void;
	/** Smooth worlds: sets one voxel of the section, a material and a density (-127 to 127, solid above 0). For smooth ground, let the density run through 0 over two or three voxels (about 48 a voxel): the surface lies where it crosses 0. SetBlock, FillBox and FillColumn write full voxels. (server only) */
	setVoxel(x: number, y: number, z: number, material: string | undefined, density: number): void;
}

/** An item lying in the world: a small server record, not an Entity. Players and scripts pick it up; it can time out, be locked to an owner and be saved with the world. A handle stays valid after the item is gone: Exists says false and the methods error. */
interface WorldItem {
	/** A bag's stacks, in order: each {Item, Count, Data}. A copy; take from the bag with TakeStack. nil for anything that is not a bag. Server only. (server only) */
	readonly contents: ({ item: string; count: number; data?: Record<string, any> | undefined; loadout?: Record<string, any> | undefined; uses?: number | undefined })[] | undefined;
	/** How many are in the stack, 1 to the item's MaxStack (a weapon is always 1). */
	readonly count: number;
	/** The table carried with the stack (durability, ammo left, quality): booleans, numbers, strings and vectors, nested 2 deep, 1 KB encoded at most. nil when it has none. A copy: change it with SetData. Server only. (server only) */
	readonly data: Record<string, any> | undefined;
	/** Which dimension it lies in (0, the shared world, by default; see Player.Dimension). Only the players in that dimension see it, get its prompt and can pick it up. Set it right after WorldItems:Spawn, in the same frame, and no other dimension ever gets it. A whole number from 0 to 2147483647; setting it is server only. On a client it reads the local player's dimension (a client only has the items of its own). */
	dimension: number;
	/** Seconds left before it despawns, or nil when it never does. Server only. (server only) */
	readonly expiresIn: number | undefined;
	/** A stable id, "wi_" and a number, the same after a save and load. */
	readonly id: string;
	/** The item it holds: an id from WorldItems:Define, or a stored weapon's id (Storage:Get). */
	readonly item: string;
	/** A weapon's loadout, up to 1 KB, kept apart from Data. nil when it has none. Server only. (server only) */
	readonly loadout: Record<string, any> | undefined;
	/** The UserId of the player it belongs to, or nil. DropFromPlayer sets it to the dropper even when it locks nothing. Server only. (server only) */
	readonly owner: string | undefined;
	/** Whether the owner's team may take it too. Server only. (server only) */
	readonly ownerTeam: boolean;
	/** Seconds the owner lock has left; -1 when it is for good; nil when nothing is locked. Server only. (server only) */
	readonly ownerUntil: number | undefined;
	/** Where it rests (cm). While a toss is flying, where it will land. */
	readonly position: Vector3;
	/** Which way it faces, in degrees. */
	readonly yaw: number;
	/** Removes the item (OnRemoved with "script"). Does nothing if it is gone already. (server only) */
	destroy(): void;
	/** Whether the item is still in the world (picked up, expired, merged or destroyed items are not). */
	exists(): boolean;
	/** Puts the item at a position, resting there (no toss, no merge). (server only) */
	moveTo(position: Vector3): void;
	/** Sets how many are in the stack, 1 to the item's MaxStack. 0 destroys the item (OnRemoved with "script"). (server only) */
	setCount(count: number): void;
	/** Replaces the table carried with the stack (nil clears it). Booleans, numbers, strings and vectors, nested 2 deep, 1 KB encoded at most. A stack with different Data no longer merges with its neighbors. (server only) */
	setData(data: Record<string, any> | undefined): void;
	/** Changes or clears the owner lock. player is a Player or a UserId; seconds is how long the lock lasts (-1 for good, 0 or left out: nothing is locked and the owner is only remembered); team true lets the owner's team take it too. Called with no player, it clears the owner. While locked, other players see the prompt as "Locked" and cannot take it, auto pickup ignores them, and OnPickingUp is not called for them. (server only) */
	setOwner(player?: Player | string | undefined, seconds?: number | undefined, team?: boolean | undefined): void;
	/** Takes from a bag: index is the stack's place in Contents (1 is the first), count how many of it (all of it when left out; more than it holds takes all). Returns what was taken as {Item, Count, Data} for your script to give the player, or nil when the bag has no such stack. An emptied stack leaves the bag, and an empty bag removes itself (OnRemoved with "picked"). Errors for an item that is not a bag. (server only) */
	takeStack(index: number, count?: number | undefined): { item: string; count: number; data?: Record<string, any> | undefined; loadout?: Record<string, any> | undefined; uses?: number | undefined } | undefined;
}

/** Helpers for angles in degrees, the unit every rotation in Mantle uses (both sides, pure: nothing replicates). Results are wrapped into -180 (not included) to 180, so a turn never goes the long way round. Errors on a value that isn't a finite number. */
interface AnglesService {
	/** The shortest turn from `from` to `to`, -180 (not included) to 180; positive turns toward larger angles. Delta(350, 10) is 20, Delta(10, 350) is -20. */
	delta(from: number, to: number): number;
	/** `from` turned `alpha` (0 to 1) of the shortest way to `to`, wrapped: Lerp(350, 10, 0.5) is 0, not 180. alpha outside 0..1 keeps turning past either end. For smooth following each frame, use a small alpha such as 1 - exp(-speed * dt). */
	lerp(from: number, to: number, alpha: number): number;
	/** `from` turned the shortest way toward `to` by at most `maxStep` degrees (0 or more), wrapped; `to` once it is within reach. Turns at a steady speed when called each frame with maxStep = degreesPerSecond * dt: MoveTowards(170, -170, 5) is 175. Errors on a negative maxStep. */
	moveTowards(from: number, to: number, maxStep: number): number;
	/** The same direction as `degrees`, wrapped into -180 (not included) to 180: Wrap(190) is -170, Wrap(-180) is 180, Wrap(720) is 0. */
	wrap(degrees: number): number;
}
const Angles: AnglesService;

/** Spawn the place's own meshes at runtime (server only). Change any mesh's look through its Entity. */
interface AssetsService {
	/** A copy a server script spawned, by its Id, on this machine; nil when this machine doesn't have it: not sent yet, destroyed, this player isn't in its list (For, SetVisibleFor), or (on a large place) it is too far away to be sent. A server script sends the Id to a client (for example in a RemoteEvent), and the client's script gets its handle here. A client's handle stops working when the copy is taken down there; when it comes back, get it again with Assets:GetLevel(id). */
	getLevel(id: string): LevelInstance | undefined;
	/** The names of the place's prefabs, for Assets:SpawnLevel. */
	getLevelNames(): (string)[];
	/** Spawn one of the place's StaticMesh assets (any mesh its asset list names, placed or not) that every player sees, and return it as an Entity. props sets how it starts: Rotation, Scale (a Vector3, or one number for all three), Material (one of the place's Material assets, for every slot), Color, Transparency, Collision ("Blocking" by default, "Overlap" or "None"), CastShadow (true by default) and Anchored (true by default: the mesh stays where scripts put it). Anchored = false makes a physics object: it falls, rolls and can be pushed, like a placed mesh with Simulate Physics on, and works with ApplyImpulse, Velocity, Anchored, Grabbable, Holdable, Collided and Constraints:Create. Two more props go with it: Mass (kg, 0.1 to 100000; computed from the mesh's size when left out) and PhysicsMaterial ("default", "rubber", "ice", "metal", "wood" or "stone"). A physics object with Collision "Overlap" or "None" blocks nothing, so it falls through the floor, as a placed one does. A mesh uploaded with the place may take a moment to appear on a player's screen while it downloads; a physics object whose mesh is still downloading on the server holds still until it is there, then falls. Spawned meshes count towards the same limit as Entity:Clone; Destroy one to make room. (server only) */
	spawn(assetId: string, position: Vector3, props?: { rotation?: Vector3 | undefined; scale?: Vector3 | number | undefined; material?: string | undefined; color?: string | undefined; transparency?: number | undefined; collision?: string | undefined; castShadow?: boolean | undefined; anchored?: boolean | undefined; mass?: number | undefined; physicsMaterial?: string | undefined } | undefined): Entity;
	/** Spawn one of the place's prefabs (a level the creator saved in the Prefabs folder beside the place's level) with its pivot at position, and return it. Every machine builds its pieces itself from the place, so a copy costs the network almost nothing. Without For, every player's machine builds every copy: spawn interiors out of sight and Destroy them when they are empty. opts: Rotation (a Vector3 of degrees: pitch, yaw, roll), Scale (one number, 0.01 to 100), For (a list of players: only the server and these players' machines build it; players who join later are not in it unless you add them with SetVisibleFor, and a player who leaves is taken off). The server always has the copy's walls and triggers, so a player not in For who walks into it is stopped by walls they can't see: put per-player copies out of reach. Dimension (1.113, a whole number): the copy belongs to that dimension from the start (LevelInstance.Dimension; For then narrows it inside that dimension). The pieces are built over the next frames: wait for Loaded before you move a player in, or they may fall before the floor is there. Every copy's lights draw on every machine that has the copy in view, so keep a prefab's lights few. Errors on an unknown name, or when the server can't keep one more copy to a list of players right now. A place may have at most 128 copies and 20000 of their pieces standing at once: a spawn past that stops the script (Destroy copies you no longer need). Markers the creator placed in the prefab (Player Starts, empty groups such as "Exit" or "Stash") are pieces you find with FindFirst, at their place in this copy whatever its rotation and scale. Example, an apartment for one player, stacked high above the map: local apt = Assets:SpawnLevel("Apartment_A", Vector3.new(0, 0, 20000 + 2500 * n), {For = {player}}); if not apt.IsLoaded then apt.Loaded:Wait() end; player:Teleport(apt:FindFirst("Exit").Position). When they leave (or in Players.PlayerRemoving), teleport them out and call apt:Destroy(). (server only) */
	spawnLevel(prefab: string, position: Vector3, opts?: { rotation?: Vector3 | undefined; scale?: number | undefined; for?: (Player)[] | undefined; dimension?: number | undefined } | undefined): LevelInstance;
}
const Assets: AssetsService;

/** The local player's avatar: open the avatar editor over the place and play their equipped emotes. On the server, read a player's own look with Player.Avatar and Player.Wearing, and dress players for the visit with SetLook. */
interface AvatarService {
	/** The avatar editor closed (client only), by the player or by CloseEditor. saved is true when the player saved a look while it was open; LookChanged says what changed once their account has it. (client only) */
	readonly editorClosed: Signal<[saved: boolean]>;
	/** The avatar editor opened on this client (client only). (client only) */
	readonly editorOpened: Signal<[]>;
	/** The local player's saved look changed (client only): once per slot whose item changed, when their account confirms a save, from the avatar editor or Mantle's own avatar screen. slot is "avatar" or a slot name such as "hair", "top" or "acc_hat"; oldItem and newItem are item ids, nil for nothing worn there. For effects and the place's own bookkeeping: the look is already the player's. (client only) */
	readonly lookChanged: Signal<[slot: string, oldItem: string | undefined, newItem: string | undefined]>;
	/** A player saved a look in the avatar editor to their session look in this place (server only): a place pick, or any pick under SaveToSession. Read it with GetLook. For example so a multi-character server can keep it in the current character. It does not fire for SetLook or ResetLook. (server only) */
	readonly sessionLookChanged: Signal<[player: Player]>;
	/** Let a player's avatar editor put these place items on them (server only). Without it a player's editor save is refused for any item the place stores that is not already on them, so a modified client cannot dress itself in the place's items. Call it with the same list you give that player's OpenEditor as options.PlaceItems. itemIds are item ids or storage names the place stores (anything else is a script error and changes nothing). It replaces the player's earlier list: an empty list takes the grant back. What is already on the player (their account look, or a look from SetLook) needs no grant; an item the place stores needs it even when the player owns it. A player who has left is a script error; false only means this world cannot grant. (server only) */
	allowEditorItems(player: Player, itemIds: (string)[]): boolean;
	/** Close the avatar editor as its Close button would, without asking: unsaved changes are put back, and a save already sent still lands. Returns false when it was not open. (client only) */
	closeEditor(): boolean;
	/** What a script-built avatar editor needs for the body: the ranges of the height and the weight, muscle, chest and hips sliders (the same numbers a look is held to), the skin-tone and eye-colour palettes (an id, a display name such as "Tone 3, warm", and its colour as #rrggbb; no colour means the avatar's own) with their defaults, the curated face textures and the number of body textures. A fresh table on every call; nil when this client has no avatar. (client only) */
	getBodyOptions(): { heightPct: { min: number; max: number; default: number }; weight: { min: number; max: number; default: number }; muscle: { min: number; max: number; default: number }; chest: { min: number; max: number; default: number }; hips: { min: number; max: number; default: number }; skinTones: ({ id: string; name: string; color?: string | undefined })[]; defaultSkinToneId: string; eyeColors: ({ id: string; name: string; color?: string | undefined })[]; defaultEyeColorId: string; faceTextures: (number)[]; bodyTextureCount: number } | undefined;
	/** The player's own look, the one on their account, as a table in the same shape as GetLook. A session look never shows here. Player.Avatar and Player.Wearing read the same look. nil when the player has no look yet. (server only) */
	getGlobalLook(player: Player): Record<string, any> | undefined;
	/** Read what a script's own editor shows for items: each one's name, thumbnail, slot and, for a clothing item, its colour areas (id, label and the item's own colour; a colour is any #RRGGBB). ids is a list of item ids, at most 100. An id that is not an item the player can see comes back in missing. The signal fires once, with ok false and an error when the items could not be read. (client only) */
	getItemInfo(ids: (string)[]): Signal<[{ ok: boolean; error?: string | undefined; items?: ({ id: string; name: string; slot: string; thumbnail?: string | undefined; version: number; tags: (string)[]; colorAreas: ({ id: string; label: string; color: string })[] })[] | undefined; missing?: (string)[] | undefined }]>;
	/** The look the player shows right now, as a plain table a script can keep in its DataStore and hand back to SetLook: their own look with the session look put over it. The same shape SetLook reads (body, hairColors, eyes, appearance and wearing, a list of {slot, itemId, colors?, tucked?, finger?}), without emotes: they belong to the player's wheel. It holds item ids only, no versions. To put a saved look back whole (a multi-character server), hand it to SetLook with Mode = "replace": in the default layer mode a slot the saved look left empty shows the player's own item. A fresh table on every call; nil when the player has no look yet. (server only) */
	getLook(player: Player): Record<string, any> | undefined;
	/** Whether the avatar editor is open on this client, whoever opened it. (client only) */
	isEditorOpen(): boolean;
	/** Page through the items the local player can wear: the ones they hold for wearing, and their own. For a script-built avatar editor. query.Slot keeps one slot ("top", "hair", "acc_hat", "avatar", ...), query.Limit is 1 to 50 (24 by default), and query.Cursor is the nextCursor of the previous page. Newest first. Items held only for use in places are not listed. The signal fires once, with ok false and an error when the list could not be read. (client only) */
	listMyItems(query?: { slot?: string | undefined; cursor?: string | undefined; limit?: number | undefined } | undefined): Signal<[{ ok: boolean; error?: string | undefined; items?: ({ id: string; name: string; slot: string; thumbnail?: string | undefined; version: number; tags: (string)[]; colorAreas: ({ id: string; label: string; color: string })[]; retired?: boolean | undefined })[] | undefined; nextCursor?: string | undefined }]>;
	/** Page through the avatar items this place stores (its avatarStorage): everything a script-built shop needs. Each entry has the storage name, the item id, the name, a thumbnail URL, the slot ("emote" lists the library's emotes) and the colour areas of a clothing item (id, label and the item's own colour). query.Slot keeps one slot, query.Tags keeps the items carrying all the tags, query.Limit is 1 to 50 (24 by default), and query.Cursor is the nextCursor of the previous page. Items come in the place's order, each once; an item the place owner may no longer use is left out. The signal fires once, with ok false and an error when the list could not be read. A local run lists the storage names only, and cannot filter. (server only) */
	listPlaceItems(query?: { slot?: string | undefined; tags?: (string)[] | undefined; cursor?: string | undefined; limit?: number | undefined } | undefined): Signal<[{ ok: boolean; error?: string | undefined; items?: ({ storageName: string; id: string; name: string; slot: string; thumbnail?: string | undefined; version: number; tags: (string)[]; colorAreas: ({ id: string; label: string; color: string })[] })[] | undefined; nextCursor?: string | undefined }]>;
	/** Open the avatar editor over the running place, where the player changes their own look while the world goes on behind it. options.Categories limits what it offers: any of "body" (the avatar, skin tone, eye color, height and the rest of Body), "hair" (hair, eyebrows, eyelashes, facial hair), "clothes" (top, bottom, footwear, socks, legwear, outerwear, gloves), "accessories" (hats, face, neck, shoulders, front, back, waist, eyewear, earrings, nose, wrists, rings), "emotes" or "all", or slot names such as "top", "socks" or "acc_hat". Leave it out for everything (only then are outfits offered). options.Title is a heading over the panel ("Barber"), up to 40 characters. options.FreezeCharacter (default true) holds the character still and turns the camera onto it; false leaves the player in control and the camera where it is. The player sees only items they own or that are free, and Save puts the look on their account exactly as Mantle's own avatar screen does. options.PlaceItems (1.114) adds a "This place" view with the items the place stores, by item id or storage name, in a scrolling list with no limit; each must be stored by the place (anything else is an error). A pick from it is worn for this visit only: Save puts it on the player's session look and never on their account, and Avatar.SessionLookChanged tells the server script. The editor shows no in-game currency. options.SaveToSession = true (1.114) saves every pick, the player's own catalog items included, to their session look in this place and never to their account; the server script reads the result with GetLook, for example to keep it as a roleplay character. Esc, the pad's B or Close shut it, asking first about unsaved changes. Returns false, opening nothing, when there is no local character, the editor or another Mantle screen is already open, the player is a Custom avatar, or a replace-mode SetLook is on without SaveToSession. An unknown category is an error. (client only) */
	openEditor(options?: { categories?: (string)[] | undefined; title?: string | undefined; freezeCharacter?: boolean | undefined; placeItems?: (string)[] | undefined; saveToSession?: boolean | undefined } | undefined): boolean;
	/** Play one of the local player's equipped emotes, by its item id (an emote on their emote wheel). Returns false, and plays nothing, when itemId is not one of their equipped emotes, when they have no character, or when called again too soon. true means the request went to the server, which checks it again and can still refuse it (the player is moving, in the air, seated or dead). (client only) */
	playEmote(itemId: string): boolean;
	/** Ask the local player to save a look to their own avatar. Mantle shows its own box, "Save this look to your avatar?", which a script cannot change, cover or skip; it answers to Enter or the pad's A (Save), Escape or the pad's B and the mouse (Cancel). look is a table in the avatar descriptor's shape, as GetLook gives (body, hairColors, eyes, appearance, wearing). Only when the player accepts is their account's look written; declining changes nothing. The signal fires once with accepted (the player said yes) and saved (the account has it now); error says why a yes did not save. Their emotes are kept as they are. A script never changes a player's account look without this box. (client only) */
	requestSaveToAccount(look: Record<string, any>): Signal<[{ accepted: boolean; saved: boolean; error?: string | undefined }]>;
	/** Take the session look off a player, so everyone sees their own look again. Returns false when they had none. (server only) */
	resetLook(player: Player): boolean;
	/** Put a whole look on a player for this visit, body included. Nothing is written to their account, and it is never saved: a script keeps a look with GetLook and puts it back with SetLook. The look is a table in the avatar descriptor's shape (a first letter in either case): body {avatarItemId, skinToneId, eyeColorId, heightPct, ...}, hairColors, eyes, appearance, and wearing, either a list of {slot, itemId, colors?, tucked?, finger?} or a table of slot name to item id ("" empties the slot). A group the look names replaces that whole group. Items are checked first: each must be stored by the place (its storage name or its item id) or be one the player holds for wearing, and fit the slot it is put in; the others are left off and listed in refused. options.Mode is "layer" (default: only what the look names changes, everything else shows the player's own look and follows their edits during the visit) or "replace" (the look is the whole look: it must name a body, everything it does not name is empty, and the player's own look never shows, also after a respawn). options.ClearClothing empties every clothing and accessory slot a layer look does not fill. The script's accessories win the accessory limit. Everyone in the session sees it, late joiners too, and it stays through death, Respawn and Spawn. Player.Avatar and Player.Wearing keep reading the player's own look. The signal fires once the items are checked, with ok false and an error when nothing was applied. (server only) */
	setLook(player: Player, look: Record<string, any>, options?: { mode?: string | undefined; clearClothing?: boolean | undefined } | undefined): Signal<[{ ok: boolean; error?: string | undefined; refused: ({ slot: string; item: string; reason: string })[] }]>;
}
const Avatar: AvatarService;

/** Give players weapons, take them away, and equip them (server only). */
interface BackpackService {
	/** One shot or swing of a player's weapon, on the server: each trigger pull of a gun (once for a shotgun's whole spread, once per round of a burst or an automatic), each arrow, spell, launched round or thrown weapon or shield, each swing of a melee weapon, a staff, a bow's bash or the fists, the start of a beam, and a gravity gun's launch. Fires whether or not it hits anything (Entity.Hit, Player.Damaged and NPC.Damaged report what it hit). toolId is the weapon's Tool id in the player's Backpack ("fists" for the fists). origin and direction are where the shot left from and the way it went: a gun's is the player's aim (Player:GetAim, before the spread), a projectile's is where it was launched and its launch direction (a bow's arc included), a swing's or a beam's is the player's aim when it started. Use it for accuracy stats, ammo counters of your own, or an alarm that hears gunshots. Example: `Backpack.Fired:Connect(function(player, toolId) shots[player] = (shots[player] or 0) + 1 end)`. (server only) (server only) */
	readonly fired: Signal<[player: Player, toolId: string, origin: Vector3, direction: Vector3]>;
	/** A consumable (a potion, a medkit, food: a weapon-builder item with the Consumable hold) was used, on the server, at the moment its effect lands: halfway through its drink or use clip. It fires for every use, whether the item has a built-in effect or not, and never for a use that was canceled (sprinting, jumping or dodging first spends nothing). toolId is the item's Tool id in the player's Backpack, docName the name the creator gave it in the builder, usesLeft how many uses it has left (0: it is gone from the Backpack), and builtInEffect whether its own effect also ran: its heal, or its stamina, hunger or thirst while your script has that pool on (false for an item whose effect is "none", where your script is the whole effect, and for a pool that is off). (server only) */
	readonly itemUsed: Signal<[player: Player, toolId: string, docName: string, usesLeft: number, builtInEffect: boolean]>;
	/** A weapon's attachments, stat multipliers or light changed: a script call, a pickup that brought a loadout, or the player's light key. Fires on the server, once the change has taken effect. (server only) */
	readonly loadoutChanged: Signal<[player: Player, toolId: string]>;
	/** The local player's Backpack changed: a Tool came or went, a different slot is in the hands, or a consumable's uses changed. Redraw from GetLocal. (client only) */
	readonly localChanged: Signal<[]>;
	/** One use of anything a player holds, on the server, whatever it is: everything Backpack.Fired counts for a weapon (each shot, launch, swing, beam start and gravity gun launch), each consumable's use as it starts (Backpack.ItemUsed is its effect moment, which a canceled use never reaches), and each use of a usable item (hold "item", which does nothing by itself: this is where your script gives it its behavior). toolId is the Tool's id in the player's Backpack ("fists" for the fists), docName its name. Guarding, aiming, reloading and switching are not uses. Example: `Backpack.ToolUsed:Connect(function(player, toolId, name) if name == "Flashlight" then toggleLamp(player) end end)`. (server only) (server only) */
	readonly toolUsed: Signal<[player: Player, toolId: string, docName: string]>;
	/** Put a whole loadout on the weapon, all or nothing: the slots it does not name end up empty, the stats it does not name go back to 1, and a loadout with no round key leaves the weapon's round as it is (1.81: ClearRound takes it off). Returns { ok = true }, or { ok = false, error = ... } as SetAttachment does ("not an option" when the loadout names an option the weapon no longer has, for the script to decide what to do). A loadout that is not the right shape errors. An ammo key is accepted and ignored: the weapon keeps the ammo it has. (server only) */
	applyLoadout(player: Player, toolId: string, loadout: { attachments?: Record<string, string> | undefined; stats?: Record<string, number> | undefined; color?: string | undefined; round?: { name: string; damageMultiplier?: number | undefined; speed?: number | undefined; color?: string | undefined } | undefined; ammo?: { magazine?: number | undefined; reserve?: number | undefined } | undefined }): { ok: boolean; error?: string | undefined };
	/** Empty the player's Backpack, leaving only fists. Returns how many Tools were removed. (server only) */
	clear(player: Player): number;
	/** Take the loaded round off the player's gun or bow: the weapon fires its own again. Returns { ok = true } (also when none was loaded), or { ok = false, error = ... } ("no tool" or "this weapon takes no rounds"). (server only) */
	clearRound(player: Player, toolId: string): { ok: boolean; error?: string | undefined };
	/** Put the Tool in this Backpack slot in the player's hands. Slots count from 0, so the hotbar key 1 is slot 0. Returns false when the slot is empty, the player is dead, or their ToolsEnabled is false. (server only) */
	equipSlot(player: Player, slot: number): boolean;
	/** The ammo of one of the player's weapons: rounds in the magazine, magazineSize (what a full magazine holds now), reserve and whether it is reloading. nil when the player does not have that Tool or it has no magazine. (Player:GetAmmo reads the weapon in the hands.) (server only) */
	getAmmo(player: Player, toolId: string): { rounds: number; magazineSize: number; reserve: number; reloading: boolean } | undefined;
	/** The attachment options the weapon's builder setup offers, by slot ("sight", "muzzle", "underbarrel", "magazine", "light", "extra"): each slot lists its option names. An empty table for a weapon with none; nil when the player does not have that weapon. (server only) */
	getAttachmentOptions(player: Player, toolId: string): Record<string, (string)[]> | undefined;
	/** What is fitted now, by slot: slot = option name (an empty slot is absent). nil when the player does not have that weapon. (server only) */
	getAttachments(player: Player, toolId: string): Record<string, string> | undefined;
	/** How many Tools the player's Backpack holds (fists not counted): the place's settings.maxCarriedTools (32 unless the place sets it) until a script calls SetCapacity. Answers while the player is respawning too. (server only) */
	getCapacity(player: Player): number;
	/** Everything done to the weapon as one plain table: { attachments = { sight = "Holo" }, stats = { damage = 1.2 }, color = "#3A5F2B" } (only what differs from a new weapon's stats; color only if the weapon was painted; round, 1.81, only while a round is loaded: the table Backpack:SetRound took). Save it with DataStore or inside an inventory entry and hand it back to ApplyLoadout or Grant. Ammo is not in it. nil when the player does not have that weapon. (server only) */
	getLoadout(player: Player, toolId: string): { attachments: Record<string, string>; stats: Record<string, number>; color?: string | undefined; round?: { name: string; damageMultiplier?: number | undefined; speed?: number | undefined; color?: string | undefined } | undefined } | undefined;
	/** The local player's Backpack as the hotbar shows it: Slots lists every Tool in a numbered slot, in slot order (Fists, which has no slot, is never listed). Slot counts from 0, as Backpack:EquipSlot does (hotbar key 1 is slot 0). Name is the inventory item's name for a Tool an inventory entry put there, else the Tool's own; Icon is that item's Icon (an ast_ image id) and is absent for a Tool without one; Item and EntryId are set for an inventory entry's Tool; Uses is a consumable's uses left. Equipped is the slot in the hands (nil with bare hands, or a Tool that holds no slot). nil while the local player has no character. Read-only: the keys and buttons for the hotbar keep working after UI:SetBuiltInHUD(false, "hotbar"). (client only) */
	getLocal(): { equipped?: number | undefined; slots: ({ slot: number; toolId: string; name: string; icon?: string | undefined; item?: string | undefined; entryId?: string | undefined; uses?: number | undefined; equipped: boolean })[] } | undefined;
	/** The round loaded on one of the player's guns or bows: Name, DamageMultiplier, Speed and Color (absent when the round has none). nil when none is loaded, the weapon takes no rounds, or the player does not have that Tool. (Player:GetRound reads the weapon in the hands.) (server only) */
	getRound(player: Player, toolId: string): { name: string; damageMultiplier: number; speed: number; color?: string | undefined } | undefined;
	/** Your own multiplier for a stat (1 until SetStat), 0.25 to 4. Errors on an unknown stat; nil when the player does not have that weapon. (server only) */
	getStat(player: Player, toolId: string, stat: string): number | undefined;
	/** The numbers the weapon has now, after its fitted attachments and your multipliers, for a creator's own UI: damage, fireRate (shots a minute), spread (degrees, the widest cone), recoil, reloadTime (seconds), magazineSize and range (cm). nil when the player does not have that weapon. (server only) */
	getStats(player: Player, toolId: string): Record<string, number> | undefined;
	/** Whether a full Backpack's pickup swaps the weapon in the player's hand for it: the place's settings.allowToolSwap (true unless the place turns it off) until a script calls SetSwapAllowed. (server only) */
	getSwapAllowed(player: Player): boolean;
	/** The ids of the Tools in the player's Backpack, in slot order. Fists, which every player always has, is never listed. Empty while the player has no character (respawning). (server only) */
	getTools(player: Player): (string)[];
	/** Give the player a weapon this place stores: item is the library item id Storage:Get returns for one of the place's storage names. Returns the new Tool's stable id. Errors for anything else -- an asset id, an object path, an item the place does not store, or a vehicle. Also errors if the stored weapon has not finished preparing or the player cannot receive it. With a loadout (the table GetLoadout returns), the weapon arrives with it on, with no pop: options the weapon no longer has are left off and the rest are fitted; a loadout that is not the right shape errors before anything is granted. An ammo key ({magazine, reserve}, as an inventory entry's Loadout has it) sets the ammo a gun or bow arrives with; without one it is full. (server only) */
	grant(player: Player, item: string, loadout?: { attachments?: Record<string, string> | undefined; stats?: Record<string, number> | undefined; color?: string | undefined; round?: { name: string; damageMultiplier?: number | undefined; speed?: number | undefined; color?: string | undefined } | undefined; ammo?: { magazine?: number | undefined; reserve?: number | undefined } | undefined } | undefined): string;
	/** Take the Tool with this id out of the player's Backpack (unequipping it first). Returns false when the player does not have it. Fists can never be removed. (server only) */
	remove(player: Player, toolId: string): boolean;
	/** Asks the server to put the Tool in this Backpack slot (from 0) in the local player's hands, as pressing its hotbar key does. Returns "sent" or why nothing was sent; the server decides, and LocalChanged follows when it has. (client only) */
	requestEquipSlot(slot: number): string;
	/** Asks the server to put away whatever the local player holds and bring out bare hands (Fists). Returns "sent" or why nothing was sent. (client only) */
	requestUnequip(): string;
	/** Fit an option of the weapon in its slot, or empty the slot with nil. Every player sees the change; a weapon in the hands dips while it happens, and the new attachments last as long as the Tool does. Returns { ok = true }, or { ok = false, error = ... } with error "no tool", "not a weapon", "unknown slot", "not an option" (not an option of this weapon for this slot) or "busy" (reloading or already changing). A smaller magazine moves the extra rounds to the reserve; a bigger one does not fill itself. (server only) */
	setAttachment(player: Player, toolId: string, slot: string, option?: string | undefined): { ok: boolean; error?: string | undefined };
	/** Set how many Tools the player's Backpack holds, a whole number from 1 to 64 (fists not counted). It lasts for the rest of the session, through respawns. Lowering it below what the player carries keeps every Tool they have; it only stops new ones until they are under it. With a full Backpack a pickup offers to swap the weapon in hand for it (see SetSwapAllowed), or shows "Backpack full". (server only) */
	setCapacity(player: Player, capacity: number): void;
	/** Turn the fitted light option's flashlight and laser on or off. A light starts off, and shows only while the weapon is in the hands. Returns false when no light option is fitted or the player does not have that weapon. (server only) */
	setLightOn(player: Player, toolId: string, on: boolean): boolean;
	/** Load a round on the player's gun or bow: Name (what your script calls it, 1 to 32 characters), DamageMultiplier (0.1 to 10, 1 if left out; applied to every hit the weapon deals: hitscan, projectiles, arrows and beams), Color ("#RRGGBB": the tracer or projectile shows in it, on every client) and Speed (0.1 to 10, 1 if left out; how fast an arrow or a launched round flies: it does nothing for a hitscan shot). Mantle has no ammo types of its own: the name means what your script makes of it, and the hits report it (Player.Damaged's weapon and round). The round stays until ClearRound, goes with a dropped weapon and comes back when it is picked up. Returns { ok = true }, or { ok = false, error = ... } ("no tool", "this weapon takes no rounds", or what was out of range). (server only) */
	setRound(player: Player, toolId: string, round: { name: string; damageMultiplier?: number | undefined; speed?: number | undefined; color?: string | undefined }): { ok: boolean; error?: string | undefined };
	/** Set your own multiplier for one of the weapon's numbers (1 until set): stat is "damage", "fireRate", "spread", "recoil", "reloadTime", "magazineSize" or "range", multiplier from 0.25 to 4. It stacks with the multipliers of the fitted attachments (the product is held to 0.25 to 4, then to the weapon file's own limits), is the same on every machine, and lasts as long as the Tool. Errors on an unknown stat or an out-of-range multiplier; returns false when the player does not have that weapon. (server only) */
	setStat(player: Player, toolId: string, stat: string, multiplier: number): boolean;
	/** Turn full-Backpack swaps on or off for the player. On, a pickup with a full Backpack and a weapon in hand reads "Swap <held> for <new>": one kneel puts the held weapon on the floor and the new one in the hand. Off (or with bare hands), the prompt shows "Backpack full" and does nothing. It lasts for the rest of the session, through respawns. (server only) */
	setSwapAllowed(player: Player, allowed: boolean): void;
	/** Paint one of the player's weapons: color is "#RRGGBB", the same format as Vehicles:SetPaintColor. Every player sees the new color. Returns false when the player does not have that Tool or it is not a weapon. (server only) */
	setWeaponColor(player: Player, toolId: string, color: string): boolean;
}
const Backpack: BackpackService;

/** The local player's view (client only): first person, a fixed camera (cut to or tweened into), a camera following an entity, the field of view and a shake. All of it goes back to Mantle's own camera when the script stops or the player respawns. */
interface CameraService {
	/** How wide the view is, in degrees, clamped to 30 to 120, or nil for Mantle's own (90). Aiming down sights still zooms in from it. (client only) */
	fieldOfView: number | undefined;
	/** "Default" (Mantle's own camera, which the player can switch between first and third person), "TopDown" or "SideScroll" (read-only: the play style's camera is on and no script has fixed the view; see Player:SetPlayStyle), "FirstPerson" (held in first person: the player cannot switch out), "Fixed" (set by SetFixed or TweenFixed) or "Follow" (set by Follow). Set it to "Default" or "FirstPerson"; setting "Default" also ends a fixed or following camera. First person applies while on foot. (client only) */
	mode: string;
	/** Fade this player's screen to a color and back, for scene cuts, teleports, death and respawn, or going in and out of a building. Camera:Fade({To = 1, Duration = 0.5}) fades to black, Camera:Fade({To = 0, Duration = 0.5}) back in. options: To (how covered the screen ends, 0 clear to 1 solid color, default 1), Duration (seconds, 0 to 60, default 0.5; 0 cuts), Color ("#RRGGBB", default black), Audio (default false: true turns all in-game sound down with the picture, all the way at 1; voice chat is not faded; a later fade back toward clear brings the sound up with the picture) and Hold (default true: the screen stays at To once there; false clears it when the fade ends, for a flash). The fade runs from wherever the screen is now, so a fade back in started halfway through a fade out turns back without a jump, and a new fade replaces the last one, its color at once. A fade ending at 0 clears the screen and the sound. Only the 3D picture fades: the HUD, script UI (labels placed in the world included) and the Esc menu draw over it and stay usable. It is kept through a respawn (so a fade can cover one) and clears at once when the script that made it stops. An unknown option or a value of the wrong type is an error that names it. A server script fades one player's screen with Player:FadeScreen; the last fade from either wins. (client only) */
	fade(options?: { to?: number | undefined; duration?: number | undefined; color?: string | undefined; audio?: boolean | undefined; hold?: boolean | undefined } | undefined): void;
	/** Keep the camera at offset from entity, looking at it, wherever it goes (Mode becomes "Follow"). offset is in world axes, so Vector3.new(0, -600, 300) keeps the camera 6 m along -Y and 3 m up; with relative true it turns with the entity's heading instead, so Vector3.new(-600, 0, 250) stays behind it. The player still moves their character. When the entity is destroyed the camera goes back to Mantle's; set Mode to "Default" or call Reset to give it back sooner. (client only) */
	follow(entity: Entity, offset: Vector3, relative?: boolean | undefined): void;
	/** Give the camera back to Mantle: Mode "Default", Mantle's field of view, no shake. While a play style is on (Player:SetPlayStyle), that is the play style's camera (top-down or side-on), not Mantle's normal one. (client only) */
	reset(): void;
	/** A ray from the camera that draws the view now, through that screen spot: x and y run from 0, 0 (top-left of the game view) to 1, 1 (bottom-right), clamped to that, whatever the window size. Direction has length 1. Works in every camera mode: Mantle's own, fixed or tweening, following, first person, or the top-down camera. Pass it to World:Raycast to find what is under a screen spot. (client only) */
	screenToRay(x: number, y: number): { origin: Vector3; direction: Vector3 };
	/** Hold the camera still at position, looking at lookAt (Mode becomes "Fixed"). The player still moves their character. Set Mode to "Default" or call Reset to give the camera back. (client only) */
	setFixed(position: Vector3, lookAt: Vector3): void;
	/** Shake the view, fading out over duration seconds. intensity is clamped to 0 to 1 and duration to 0 to 3; a new shake replaces one still running, and 0 stops it. Does nothing when the player turned on Reduced motion or turned Camera shake off. (client only) */
	shake(intensity: number, duration: number): void;
	/** Move the camera smoothly from where the view is now to position, looking at lookAt, over seconds (0 to 60), then hold it there like SetFixed. Mode is "Fixed" from the start. style and direction ease it as they do Entity:Tween (Linear and Out unless given). Returns a signal that fires once when the camera arrives; it never fires if SetFixed, TweenFixed, Follow, Mode or Reset takes the camera first. (client only) */
	tweenFixed(position: Vector3, lookAt: Vector3, seconds: number, style?: string | undefined, direction?: string | undefined): Signal;
	/** Where a world point lands on screen (X and Y from 0 to 1, as in ScreenToRay), and whether it is in front of the camera and inside the view (OnScreen). A point in front of the camera but outside the view still gets its X and Y (below 0 or above 1) with OnScreen false, so you can point an arrow toward it; a point behind the camera gives X 0, Y 0 and OnScreen false. (client only) */
	worldToScreen(position: Vector3): { x: number; y: number; onScreen: boolean };
}
const Camera: CameraService;

/** React to what players say in chat, post lines from the place, and run private team chat and whispers. */
interface ChatService {
	/** A player said something in chat. text is what everyone saw: already filtered, so masked words stay masked. On the server it fires for every player's line, a second or so after it was sent; on a client, for each player line this player's chat box shows (so never for someone they blocked). Lines from Chat:SendSystemMessage never fire it. */
	readonly messagePosted: Signal<[player: Player, text: string]>;
	/** A player's whisper was delivered. You learn who whispered to whom, never what was said: whispers are private to their two players. Server only. Use it to log or limit whispering (Chat:SetWhisperBlocked). Example: Chat.WhisperSent:Connect(function(from, to) print(from.Name .. " whispered to " .. to.Name) end) */
	readonly whisperSent: Signal<[sender: Player, recipient: Player]>;
	/** The whisper mode set with Chat:SetWhisperMode: "Everyone", "Team" or "Nobody". (server only) */
	getWhisperMode(): string;
	/** Make a chat command: when a player types /name in the chat box, handler runs on the server with that player, args (the text after the name, as typed) and words (args split on spaces; double quotes keep spaces together), and the line is not posted for anyone, the sender included. name is letters, digits, _, - and . (1 to 32 characters, a leading / is ignored, case does not matter); "w" and "whisper" are taken by whispers. A /word nobody registered is posted as ordinary chat, as before. Several handlers can share a name, and all of them run; Disconnect the returned Connection to remove yours, and a script's commands go when it stops. A place has at most 64 command names while the server runs. A command is held to chat's limits: at most 500 characters and 30 commands a minute per player (counted apart from their chat lines), or the player's chat box says so and nothing runs. args is what the player typed, not filtered: to show it to others, post it with Chat:SendSystemMessage or Chat:SendToPlayers, which run the chat filter but allow the whole server only 10 lines a minute, so a busy /me can lose lines. Example: Chat:RegisterCommand("team", function(player) Chat:SetAudience(player, Teams:GetPlayers(player.Team)) end) -- /team talks to your team (server only) */
	registerCommand(name: string, handler: (player: Player, args: string, words: (string)[]) => void): Connection;
	/** Post a line from the place into chat, drawn apart from what players say: to everyone, or only to player when you pass one. It goes through the same chat filter as player text, so a line with words that aren't allowed is masked or never shown. At most 500 characters, and at most 10 lines a minute per server. Returns false when it cannot be sent right now: over that limit, the player has no verified account yet, or this server has no session chat (a local test run). (server only) */
	sendSystemMessage(text: string, player?: Player | undefined): boolean;
	/** Post a private line from the place to a list of players, drawn apart from what players say, and seen by nobody else: a team message, a hint to the people holding the flag. It goes through the same chat filter as everything else, and Mantle stores it so that only those players can read it back. At most 10 players and 500 characters. It is one line however many players it is for, and counts as one of the server's 10 place lines a minute (Chat:SendSystemMessage shares that limit). Players with no verified account yet are skipped. Returns false when it cannot be sent right now. Example: Chat:SendToPlayers(Teams:GetPlayers("Red"), "Your flag was taken!") (server only) */
	sendToPlayers(players: (Player)[], text: string): boolean;
	/** Make what a player types in chat reach only the players in recipients (and the player themselves): a team channel. Leave recipients out, or pass nil, to let everyone see their lines again. The chat filter still checks every line, a player's own blocks still hide them, and every line can still be reported; this only ever shows a line to fewer people. Mantle stores such a line so that only the sender and these recipients can read it back; it is still kept for moderation. At most 128 recipients. Returns false when the player is not verified yet or the list is too long. Lasts until the player leaves. Example: Chat:SetAudience(p, Teams:GetPlayers(p.Team)) -- p now talks to their team only (server only) */
	setAudience(player: Player, recipients?: (Player)[] | undefined): boolean;
	/** Stop (true) or allow (false) one player sending or receiving whispers, whatever the mode: for players who are dead, jailed or out of the round. A refused whisper tells the sender so. Returns false when the player is not verified yet. Lasts until the player leaves. Example: Chat:SetWhisperBlocked(deadPlayer, true) (server only) */
	setWhisperBlocked(player: Player, blocked: boolean): boolean;
	/** Choose who players may whisper to: "Everyone" (the default), "Team" (only to someone on their own team, see Teams) or "Nobody" (whispers are off). Players whisper by typing /w name message in the chat box (the name in quotes if it has spaces). A whisper is filtered, rate-limited, reportable and hidden by blocks like any chat line, is shown only to the sender and the recipient, and is never given to Chat.MessagePosted. A refused whisper tells the sender so. Mantle stores a whisper so that only its two players can read it back; like all chat it is kept for moderation. Example: Chat:SetWhisperMode("Team") (server only) */
	setWhisperMode(mode: string): void;
}
const Chat: ChatService;

/** Collision layers: sort the objects of your place into named layers and decide which layers bump into which. Make a layer with CreateLayer (up to 8), put an object on it with entity.CollisionLayer = "Name", then use SetLayerCollides to let two layers pass through each other. Every object starts on the "Default" layer, which collides with everything, and players stay on Default: layers sort your props and never let a player through a wall (to let teammates pass through each other use Teams.TeammatesCollide). A layer also narrows World:Raycast, Spherecast, Blockcast, GetEntitiesInRadius and GetEntitiesInBox with params.Layers and params.ExcludeLayers. Server only. */
interface CollisionService {
	/** Make a collision layer. name is 1 to 32 characters (not case-sensitive), must be new and cannot be "Default". A place can have 8 layers. A new layer collides with every layer, itself included, until you change a pair. Example: Collision:CreateLayer("Debris") (server only) */
	createLayer(name: string): void;
	/** Whether objects on layer a and objects on layer b bump into each other (true unless SetLayerCollides turned it off). "Default" collides with everything. (server only) */
	getLayerCollides(a: string, b: string): boolean;
	/** The names of the layers you made ("Default" is always there and not listed). (server only) */
	getLayers(): (string)[];
	/** Delete a layer. Objects on it go back to the Default layer. (server only) */
	removeLayer(name: string): void;
	/** Say whether objects on layer a and objects on layer b bump into each other. false lets them pass through one another (a and b can be the same layer, to make its objects pass through each other). Both layers must exist, and "Default" cannot be changed: it always collides with everything, so objects still meet players and the world. Example: Collision:SetLayerCollides("Debris", "Debris", false) (server only) */
	setLayerCollides(a: string, b: string, collides: boolean): void;
}
const Collision: CollisionService;

/** Join physics entities with welds, hinges, sliders, ball joints and ropes while the place runs (server only). */
interface ConstraintsService {
	/** Join two physics entities, or one to the world, and return the joint. Type is "weld" (holds them as they are), "hinge" (EntityA turns about Axis, and only that), "slider" (EntityA moves along Axis, and only that, without turning), "ball" (the anchors stay together and EntityA turns about them) or "rope" (the anchors stay within Length of each other). EntityA is the physics entity the joint holds and EntityB another; leave EntityB out to join EntityA to the world. AnchorA is where on EntityA the joint is, in its own space ((0, 0, 0), its middle, by default); AnchorB where on EntityB (a point in the world without it), by default wherever AnchorA is now. Axis is a direction in EntityA's own space ((0, 0, 1) by default): a hinge turns about it, a slider moves along it, and a ball twists about it, its swing cone centered on it. Limits is {min, max} from where the joint is now, min at most 0 and max at least 0: degrees a hinge may turn, or cm a slider may move. A ball's SwingLimit is the most degrees its axis may tilt (a cone) and TwistLimit the most degrees it may twist either way (0: none); leave either out to turn freely that way. A hinge's or a slider's Motor is {Mode, Target, MaxForce, MaxSpeed}: Mode "position" (the default) drives it to Target (degrees or cm from where it is now, inside its Limits) at up to MaxSpeed (degrees or cm a second; by default as fast as it can go and still stop on Target without swinging past) and "speed" at Target (degrees or cm a second), pushing with at most MaxForce (newton-meters for a hinge, newtons for a slider); change it later with Constraint:SetMotor. A rope's Length is in cm, by default how far apart the anchors are now. Pull the joint harder than BreakForce newtons and it breaks for good (Broken fires). The two entities stop colliding with each other. Players see the entities move; nothing of the joint itself is sent. A place holds at most 200 joints, its own included. (server only) */
	create(params: { type: string; entityA: Entity; entityB?: Entity | undefined; anchorA?: Vector3 | undefined; anchorB?: Vector3 | undefined; axis?: Vector3 | undefined; limits?: (number)[] | undefined; swingLimit?: number | undefined; twistLimit?: number | undefined; motor?: { mode?: string | undefined; target: number; maxForce: number; maxSpeed?: number | undefined } | undefined; length?: number | undefined; breakForce?: number | undefined }): Constraint;
	/** The joint a place's Constraint entity made, as a Constraint, so a script can hear it break, drive its motor or remove it; nil for any other entity. (server only) */
	fromEntity(entity: Entity): Constraint | undefined;
}
const Constraints: ConstraintsService;

/** Recipes and a per-player craft queue. A server script defines recipes once, at startup; players craft them from the default screen or a script's own. It works on a player's Inventory: Craft takes a job's inputs when it is queued, then the server runs the job for its Seconds (through death, with the screen closed) and puts the outputs in the inventory. Results are "ok" or why not: "not_started", "not_loaded", "unknown_recipe", "not_known", "not_enough", "unknown_item", "queue_full", "station", "no_recipe", "no_entry", "too_large", or the text a hook gave. */
interface CraftingService {
	/** A job finished and its outputs are in the player's inventory; entryIds are the entries that took them. (server only) */
	readonly crafted: Signal<[player: Player, id: string, entryIds: (string)[]]>;
	/** A player found a hidden recipe by combining items. (server only) */
	readonly discovered: Signal<[player: Player, id: string]>;
	/** The local player's craft queue changed (a job was queued, started, finished or cancelled, or began waiting). The queue is the same table GetQueue returns. (client only) */
	readonly queueChanged: Signal<[queue: { now: number; jobs: ({ id: number; recipe: string; seconds: number; startTime?: number | undefined; endTime?: number | undefined; waiting: boolean; waitReason?: string | undefined })[] }]>;
	/** Cancels the job at jobIndex in the player's queue (from 1) and gives its inputs back, or cancels every job when jobIndex is left out. Returns "ok" or "no_job". (server only) */
	cancel(player: Player, jobIndex?: number | undefined): string;
	/** Tries to find a hidden recipe by combining 2 to 8 of the player's entries: the recipe whose input items are exactly those items (Keep and counts ignored), and which the player holds every count of. It unlocks the recipe, fires Crafting.Discovered and shows the player "New recipe: <name>"; it does not craft. Returns "ok"; "no_recipe" when nothing matches (the player sees "Nothing happens"); "already_known"; or "no_entry". (server only) */
	combine(player: Player, entryIds: (string)[]): string;
	/** Queues times (1 to 99, default 1) jobs of a recipe for the player. Each job is one place in the player's queue (at most 10) and takes its inputs now: all of them, or nothing is queued and the result is "not_enough". The queue runs one job after another on the server's clock, through death and with the screen closed, and stops when the player leaves (the inputs of unfinished jobs go back before the leave save). A job whose outputs do not fit waits at 100% and finishes once room is made. Returns "ok" or why not ("unknown_recipe", "not_known", "queue_full", "station", ...). OnCrafting is not called for the script's own Craft. (server only) */
	craft(player: Player, id: string, times?: number | undefined): string;
	/** Defines a recipe, or replaces the one with that Id. Id is 1 to 48 of a-z, 0-9 and _. Inputs is 1 to 8 of {Item, Count, Keep?}: Keep = true needs the item but does not use it up (a knife, a hammer). Outputs is 1 to 4 of {Item, Count, Data?, Loadout?}. Seconds (0 to 600, default 0: instant) is how long a job runs. Hidden recipes are unknown until a player finds them by combining their items (Crafting:Combine) or a script unlocks them; a recipe without Hidden is known to everyone. Station is a tag: the player must be within 300 cm of an entity with that tag when a job is queued and when it finishes. Category (up to 24 characters) groups recipes on the screen; Name (up to 48) defaults to the first output item's name. A place can define 1024 recipes. (server only) */
	define(recipe: { id: string; inputs: ({ item: string; count: number; keep?: boolean | undefined })[]; outputs: ({ item: string; count: number; data?: Record<string, any> | undefined; loadout?: Record<string, any> | undefined })[]; seconds?: number | undefined; hidden?: boolean | undefined; station?: string | undefined; category?: string | undefined; name?: string | undefined }): void;
	/** The recipes the local player knows, in the order they were defined: {Id, Name, Category?, Station?, Seconds, Inputs, Outputs}. A hidden recipe the player has not found is not in the list (the server never sends it). Empty while no inventory is started. (client only) */
	getKnown(): ({ id: string; name: string; category?: string | undefined; station?: string | undefined; seconds: number; inputs: ({ item: string; count: number; keep?: boolean | undefined })[]; outputs: ({ item: string; count: number })[] })[];
	/** The local player's craft queue, first job first. Id names a job for as long as it is queued (RequestCancel takes it). Now, StartTime and EndTime are on the same clock (seconds), so a progress bar is (Now - StartTime) / Seconds; StartTime and EndTime exist only for a job that has started. A job whose time is up but whose outputs cannot be delivered has Waiting = true and WaitReason "full", "too_large" or "station". (client only) */
	getQueue(): { now: number; jobs: ({ id: number; recipe: string; seconds: number; startTime?: number | undefined; endTime?: number | undefined; waiting: boolean; waitReason?: string | undefined })[] };
	/** Whether the player knows the recipe: it is not Hidden, or they found or were given it. false for a recipe nobody defined and for a player whose inventory is not started. (server only) */
	isKnown(player: Player, id: string): boolean;
	/** Makes a hidden recipe unknown to the player again (a recipe without Hidden stays known to everyone). Returns "ok" or "unknown_recipe". (server only) */
	lock(player: Player, id: string): string;
	/** Called on the spot before a player's own craft request is queued (the handler may not wait). Return false to refuse it, and as a second value the reason the player sees (Luau: return false, "Not yet"; any language: return the reason text on its own). A handler that errors refuses it too ("the place's script failed"). Raised for the player's own requests, not for the script's own Craft calls. (server only) */
	onCrafting(handler: (info: { player: Player; recipe: string; times: number }) => any): Connection;
	/** Asks the server to cancel the job with this Id (from GetQueue: positions shift as jobs finish, an Id does not), or every job when it is left out. Returns "sent" or why nothing was sent; a job that has finished by the time the server looks is "no_job" and nothing else is cancelled. (client only) */
	requestCancel(jobId?: number | undefined): string;
	/** Asks the server to combine 2 to 8 of the local player's entries (see Combine). Returns "sent" or why nothing was sent. At most 2 a second. (client only) */
	requestCombine(entryIds: (string)[]): string;
	/** Asks the server to queue times (1 to 99, default 1) jobs of a recipe the local player knows. Returns "sent" or why nothing was sent; the server decides (OnCrafting may refuse) and QueueChanged follows. (client only) */
	requestCraft(id: string, times?: number | undefined): string;
	/** Makes a hidden recipe known to the player (saved with their inventory). Returns "ok" or "unknown_recipe". (server only) */
	unlock(player: Player, id: string): string;
}
const Crafting: CraftingService;

/** Control the ambient crowds a place's CrowdSpawners walk: how many, on or off, moving or frozen (server only). Hear where their people go (client only). Crowds are for backdrops and cinematics: they run on each client, have no collision and can't be hit, talked to or possessed, so use script NPCs for anything players interact with. */
interface CrowdsService {
	/** One of a CrowdSpawner's people arrived at one of its points of interest and stops there a while (client only). npc says which of the crowd's people it was: the same number is the same person on every player's screen, and they all see the arrival at about the same moment. Play a greeting, open a shop's door, count visitors. Arrivals during a clock re-sync right after joining are not reported. (client only) */
	readonly pointReached: Signal<[spawner: Entity, point: Entity, npc: number]>;
	/** The crowd of a CrowdSpawner the place placed. Every player sees what you set on it. Errors if the entity is not a CrowdSpawner (a clone of one has no crowd) or no longer exists. (server only) */
	get(spawner: Entity): Crowd;
}
const Crowds: CrowdsService;

/** Durable saved data for this place (server only). */
interface DataStoreService {
	/** A change made with Set, SetForPlayer or Remove was not saved, and the key goes back to what is stored. reason is "conflict" (another server changed the key, or it already had a saved value that had not loaded), "quota" (the place is at its saved-data limit), "invalid" (the server refused the value) or "unknown" (no answer, so whether it was saved could not be found out). It fires once the key has been read again, so Get inside the handler returns the stored value (the last known one if that read failed). player and userId are given for a player's key; player is nil once they have left. Example: DataStore.SaveFailed:Connect(function(key, player, reason) warn(key .. " not saved: " .. reason) end) (server only) */
	readonly saveFailed: Signal<[key: string, player: Player | undefined, reason: string, userId: string | undefined]>;
	/** This place's saved value for key, from the local cache (nil if never set, removed, or not loaded yet: WhenDataLoaded tells which). (server only) */
	get(key: string): any;
	/** This player's saved value for key, from the local cache (nil if never set, removed, or not loaded yet). In PlayerAdded it has usually not loaded yet: wait for WhenPlayerDataLoaded first. (server only) */
	getForPlayer(player: Player, key: string): any;
	/** The ordered store with this name: whole-number values for this place, read back sorted, for leaderboards. A place can fill 32 stores. (server only) */
	getOrderedDataStore(name: string): OrderedDataStore;
	/** Whether this place's saved data has loaded. Until it has, Get reads nil for a key that has a saved value, and a Set of such a key is discarded. (server only) */
	isDataLoaded(): boolean;
	/** Whether this player's saved data has loaded, like IsDataLoaded. False again for a moment when they come back to a server they left, while it is read afresh. (server only) */
	isPlayerDataLoaded(player: Player): boolean;
	/** One page (up to 100) of this place's saved keys that start with prefix, in key order, from the local cache like Get. Pass nextCursor back for the next page; it is nil on the last one. (server only) */
	listKeys(prefix?: string | undefined, cursor?: string | undefined): { keys: (string)[]; nextCursor?: string | undefined };
	/** One page of this player's saved keys, like ListKeys. (server only) */
	listKeysForPlayer(player: Player, prefix?: string | undefined, cursor?: string | undefined): { keys: (string)[]; nextCursor?: string | undefined };
	/** Delete key from this place's saved data. Get reads nil at once; removed from the backend asynchronously, like Set. (server only) */
	removeKey(key: string): void;
	/** Delete key from this player's saved data, like RemoveKey. (server only) */
	removeKeyForPlayer(player: Player, key: string): void;
	/** Save key for this place: a boolean, number, string, or table of those (nested up to 4 deep, 64 KB encoded). Applies to the local cache immediately; saved to the backend asynchronously. (server only) */
	set(key: string, value: any): void;
	/** Save key scoped to this player, with the same values as Set. Applies to the local cache immediately; saved to the backend asynchronously. (server only) */
	setForPlayer(player: Player, key: string, value: any): void;
	/** A Signal that fires once with true when this place's saved data has loaded (on the next frame if it already has), or false if this server has none. Call :Wait() on it straight away, or :Once(handler). (server only) */
	whenDataLoaded(): Signal<[boolean]>;
	/** Like WhenDataLoaded, for this player's saved data; false if they leave first. Example: if DataStore:WhenPlayerDataLoaded(player):Wait() then coins = DataStore:GetForPlayer(player, "coins") or 0 end (server only) */
	whenPlayerDataLoaded(player: Player): Signal<[boolean]>;
}
const DataStore: DataStoreService;

/** Tools for finding where a script spends its time. Wrap a stretch of code in ProfileBegin(label) and ProfileEnd(): every label's calls and milliseconds are added up. The developer console (F8, the place's owner only) lists client scripts' sections on its Monitors page beside each script's CPU use; GetProfile returns this script's own (print it from a server script). Measuring changes nothing about the CPU budget, and a script that never calls these pays nothing. */
interface DebugService {
	/** This script's sections, the most total time first: Label, Calls (how many times it ended), TotalMs, MaxMs (the longest single call) and MsPerSecond (over about the last second). Empty when the script has timed nothing. Example: for _, s in Debug:GetProfile() do print(s.Label, s.Calls, s.TotalMs, s.MaxMs) end */
	getProfile(): ({ label: string; calls: number; totalMs: number; maxMs: number; msPerSecond: number })[];
	/** Starts timing a section named label (1 to 64 characters) until the matching ProfileEnd. Sections can sit inside each other (up to 32 deep; opening one more drops the oldest open one untimed, as left open by an error before its ProfileEnd); an outer section's time includes its inner ones. One stack of open sections is shared by the whole script, so end a section before anything else can run. Times are wall-clock, so a wait or yield inside a section counts too: keep sections around code that runs straight through. A script can time up to 64 different labels. Errors on an empty or long label or too many labels. A module's own top-level code is not timed (its functions are, under the script that calls them). Example: Debug:ProfileBegin("pathfinding"); local path = findPath(a, b); Debug:ProfileEnd() */
	profileBegin(label: string): void;
	/** Ends the innermost open section and adds its time to its label. Pass the label to check it is the one you meant to end (an empty label checks nothing). Errors when no section is open, or when label is given and the innermost open section has another name (that section stays open). */
	profileEnd(label?: string | undefined): void;
	/** Forgets this script's section totals and closes any section it has open, to measure a fresh stretch (one round, one wave). */
	resetProfile(): void;
}
const Debug: DebugService;

/** The developer console the place's owner opens with F8 (Test Locally, a development build, or the owner of a private server). It shows this client's script output (print, warn, error) and monitors. Mantle defines no commands: a client script adds its own here and answers them when the owner types them. Nobody else sees the console, and nothing changes for players who never open it. */
interface DevConsoleService {
	/** The owner typed a registered command in the console. name is the command as registered; args are the words after it (double quotes keep spaces together). Every client script connected here hears every command: check name and ignore the ones that are not yours. (client only) */
	readonly command: Signal<[name: string, args: (string)[]]>;
	/** Adds a console command. name is letters, digits, _, - and . (1 to 32 characters); help is one line shown in the console's command list (up to 120 characters). A place holds at most 32 commands, and a name another script already holds is refused. Registering your own name again updates its help. The command runs when the owner types it: the Command signal fires with the name and the arguments. Registered commands go away when the script stops. (client only) */
	register(name: string, help?: string | undefined): void;
	/** Removes a command this script registered. Errors when the command is not this script's. (client only) */
	unregister(name: string): void;
}
const DevConsole: DevConsoleService;

/** Show Mantle's built-in visual effects anywhere in the world. Play makes a puff of particles (smoke, fire, sparks, dust, glow, explosion, impact, muzzle flash, blood, splash, confetti, heal), Beam draws a short tracer line between two points, and Decal leaves a mark such as a bullet hole or a scorch on a surface. All are cosmetic: they do not hurt anyone or change the world. Example: Effects:Play("Explosion", Vector3.new(0, 5, 0)) */
interface EffectsService {
	/** Draw a short-lived glowing beam (a tracer or a zap) from one point to another, then it fades. params: Color ("#RRGGBB", the beam's own look by default), Width (how thick, 0.5 to 100 cm, 4 by default) and Duration (how long it shows, 0 to 5 seconds, 0.15 by default); numbers out of range are clamped. A line longer than 1000 m is cut short. A client or a server holds at most 16 beams at once; a new one past that replaces the oldest. Use it for tracers, lightning bolts, lasers or showing a link between two things. Example: Effects:Beam(Vector3.new(0, 2, 0), Vector3.new(0, 2, 40), {Color = "#FF3030", Duration = 0.2}). From a client script only this player sees it; from a server script every player does, but not one who joins later. A dedicated server shows nothing. At most 10 effect calls a frame per script (Play, Beam and Decal count together), and a server script at most 10 a second (bursts of 20); past either the script stops. From 1.113 a server script's params.Dimension (a whole number, see Player.Dimension) shows it only to the players in that dimension; without it every player sees it, as before. */
	beam(from: Vector3, to: Vector3, params?: { color?: string | undefined; width?: number | undefined; duration?: number | undefined; dimension?: number | undefined } | undefined): void;
	/** Leave a mark on a surface at position, facing along normal (the direction the surface faces, such as a raycast hit's normal; it does not need to be exactly length 1). params.Style picks the mark: "BulletHole" (a dark hole with a scuffed ring, the default), "Scorch" (a ragged soot patch) or "Splat" (a paint-like blob with droplets, blue by default). Color ("#RRGGBB") tints it, Size is how wide it is (2 to 500 cm, 30 by default) and Lifetime how many seconds it stays before fading away (0.1 to 60, 20 by default); numbers out of range are clamped. A player's machine keeps at most 64 script decals at once (fewer on a low Effects quality setting); a new one past that removes the oldest. Example: local hit = World:Raycast(origin, direction); if hit then Effects:Decal(hit.Position, hit.Normal, {Style = "Scorch", Size = 80}) end. From a client script only this player sees it; from a server script every player does, but not one who joins later. A dedicated server shows nothing. At most 10 effect calls a frame per script (Play, Beam and Decal count together), and a server script at most 10 a second (bursts of 20); past either the script stops. From 1.113 a server script's params.Dimension (a whole number, see Player.Dimension) shows it only to the players in that dimension; without it every player sees it, as before. */
	decal(position: Vector3, normal: Vector3, params?: { style?: string | undefined; color?: string | undefined; size?: number | undefined; lifetime?: number | undefined; dimension?: number | undefined } | undefined): void;
	/** Show a built-in particle effect at position for a moment, then it is gone. archetype is one of (any case; "Muzzle Flash" and "muzzle_flash" work too): "Smoke" (a soft gray column), "Fire" (flames), "Sparks" (a spray of hot sparks), "Dust" (a slow brown puff), "Glow" (a soft light mist), "Explosion" (a fireball with smoke and sparks), "Impact" (sparks and dust where something hits), "MuzzleFlash" (the flash at a gun's mouth), "Blood" (a small stylized red spray for a hit), "Splash" (water droplets), "Confetti" (a party burst in three colors) or "Heal" (green sparkles rising). The bursts (Explosion, Impact, MuzzleFlash, Blood, Splash, Confetti) play for a fraction of a second; the others for params.Duration seconds (1 by default, 0 to 10). params tune the look, each the archetype's own by default: Color ("#RRGGBB"; on Confetti it is the first of the three colors), Size (particle size, 1 to 1000 cm; a bigger Size makes a bigger explosion all through), Rate (particles a second, 0 to 200), Speed (0 to 5000 cm/s), Lifetime (how long each particle lives, 0.05 to 10 seconds) and Duration; numbers out of range are clamped. Particles leave along +Z, or along Rotation's up (a Vector3 of pitch, yaw and roll). On a low Effects quality setting a player sees the main layer only. Example: Effects:Play("Explosion", Vector3.new(0, 5, 0), {Size = 250, Color = "#44AAFF"}). From a client script only this player sees it; from a server script every player does, but not one who joins later. A dedicated server shows nothing. At most 10 effect calls a frame per script (Play, Beam and Decal count together), and a server script at most 10 a second (bursts of 20); past either the script stops. From 1.113 a server script's params.Dimension (a whole number, see Player.Dimension) shows it only to the players in that dimension; without it every player sees it, as before. */
	play(archetype: string, position: Vector3, params?: { color?: string | undefined; size?: number | undefined; rate?: number | undefined; speed?: number | undefined; lifetime?: number | undefined; duration?: number | undefined; rotation?: Vector3 | undefined; dimension?: number | undefined } | undefined): void;
}
const Effects: EffectsService;

/** The time of day, the weather, the sky, the fog and the screen's color, the same for everyone on the server. Everyone can read them; server scripts can change them, and every player sees the change. */
interface EnvironmentService {
	/** How strongly bright things glow, from 0 (no glow) to 4, or nil for the game's own. Set it on the server. */
	bloom: number | undefined;
	/** The hour, as TimeOfDay. Set it (server) to jump the clock: 21 is night. Any number works and wraps around 24. The clock keeps running from there at TimeScale. */
	clockTime: number;
	/** How much of the sky is cloudy right now, from 0 to 1. */
	readonly cloudCover: number;
	/** A color-grading look for the whole picture: "Warm", "Cool", "Noir", "Sepia", "Vivid" or "Faded", or nil for none. Set it on the server; ColorGradingIntensity says how strongly it shows. */
	colorGrading: string | undefined;
	/** How strongly ColorGrading shows: 1 is the full look, 0 is none of it, from 0 to 1. Set it on the server. */
	colorGradingIntensity: number;
	/** Tint the whole picture: "#RRGGBB", where "#FFFFFF" is unchanged. Set it on the server; nil sets it back to "#FFFFFF". */
	colorTint: string;
	/** The picture's contrast: 1 is unchanged, from 0 to 2. Set it on the server. */
	contrast: number;
	/** How long one day lasts, in real minutes: 30. */
	readonly dayLength: number;
	/** Brighten (above 0) or darken (below 0) the whole picture, in stops, from -4 to 4: 0 is the game's own exposure and +1 doubles the brightness. It adds to the game's own exposure; while set (not 0) it also replaces the place's own exposure bias. Set it on the server. */
	exposureBias: number;
	/** The fog's color as "#RRGGBB", or nil for the sky's own. Set it on the server. */
	fogColor: string | undefined;
	/** How thick the fog is, times the weather's own: 1 is unchanged, 0 clears it, up to 4. Set it on the server. */
	fogDensity: number;
	/** True while the sun is below the horizon. */
	readonly isNight: boolean;
	/** How hard it is raining right now, from 0 (dry) to 1 (a storm). */
	readonly rainIntensity: number;
	/** How colorful the picture is: 1 is unchanged, 0 is black and white, up to 2. Set it on the server. */
	saturation: number;
	/** true shows the stars (even by day), false hides them, nil lets them come out at night on their own. Set it on the server. */
	starsVisible: boolean | undefined;
	/** How bright the sun (and by night the moon) is, times its own: 1 is unchanged, 0 to 4. Set it on the server. */
	sunIntensityScale: number;
	/** The hour, from 0 up to 24: 6 is sunrise, 12 is noon, 18 is sunset. Every server starts at 9. */
	readonly timeOfDay: number;
	/** How fast the clock runs: 1 is the normal 30-minute day, 0 stops it, 2 is twice as fast. Set it (server) from 0 to 60; the hour carries on from where it is. */
	timeScale: number;
	/** How dark the picture's corners are, from 0 to 1, or nil for the game's own. Set it on the server. */
	vignette: number | undefined;
	/** The weather, or the weather it is changing to: Clear, PartlyCloudy, Cloudy, Overcast, Foggy, LightRain, Rain, Storm, LightSnow, Snow, Blizzard, DustCalm or DustStorm. */
	readonly weather: string;
	/** Lightning flashed (client only), at the same moment for everyone. The default sky already shows the bolt and plays its thunder. (client only) */
	readonly lightningStrike: Signal<[]>;
	/** A server script changed an environment property: the argument names it ("ClockTime", "TimeScale", "Weather", "CloudCover", "FogDensity", "FogColor", "StarsVisible", "SunIntensityScale", "ExposureBias", "Saturation", "Contrast", "Vignette", "ColorTint", "Bloom", "ColorGrading" or "ColorGradingIntensity"). Fires everywhere, a player who joins later included. The clock running on by itself is not a change. */
	readonly propertyChanged: Signal<[property: string]>;
	/** The weather started changing. The argument is the new weather, as in Environment.Weather. */
	readonly weatherChanged: Signal<[weather: string]>;
	/** Take away this player's own look from SetLocalLook (client only): the picture follows the server's values again. (client only) */
	clearLocalLook(): void;
	/** Stop the clock where it is: the same as setting TimeScale to 0. Set TimeScale to 1 to start it again. (server only) */
	freezeClock(): void;
	/** Let the weather change on its own again after SetWeather, blending back over blendSeconds (0 to 600, 90 when left out). (server only) */
	resumeNaturalWeather(blendSeconds?: number | undefined): void;
	/** Cover this much of the sky with cloud, from 0 to 1, whatever the weather; nil gives the weather its own clouds back. The sun dims and the stars fade under heavy cover. (server only) */
	setCloudCover(cover?: number | undefined): void;
	/** Change how the picture looks for this player only (client only). look holds any of ExposureBias (-4 to 4), Saturation (0 to 2), Contrast (0 to 2), Vignette (0 to 1), ColorTint ("#RRGGBB"), Bloom (0 to 4), ColorGrading ("Warm", "Cool", "Noir", "Sepia", "Vivid" or "Faded") and ColorGradingIntensity (0 to 1), taken as the properties of the same names take them. What look sets wins over the server's values; what it leaves out follows them. Each call replaces the last look whole, and the look goes when this script stops. Time and weather stay the same for everyone. From the server, send one player a look with a Remote's FireClient and call this in its OnClientEvent. (client only) */
	setLocalLook(look: { exposureBias?: number | undefined; saturation?: number | undefined; contrast?: number | undefined; vignette?: number | undefined; colorTint?: string | undefined; bloom?: number | undefined; colorGrading?: string | undefined; colorGradingIntensity?: number | undefined }): void;
	/** Hold the weather at Clear, PartlyCloudy, Cloudy, Overcast, Foggy, LightRain, Rain, Storm, LightSnow, Snow, Blizzard, DustCalm or DustStorm until ResumeNaturalWeather, changing to it over blendSeconds (0 to 600, 90 when left out). A Storm brings lightning. The snow and dust weathers (LightSnow, Snow, Blizzard, DustCalm, DustStorm) never come on their own. (server only) */
	setWeather(weather: string, blendSeconds?: number | undefined): void;
}
const Environment: EnvironmentService;

/** Named events that let scripts on the same side talk to each other, in any language. */
interface EventsService {
	/** The event with this name; connect to it or Fire it. Doesn't cross the network (use Net:Remote for that). */
	get(name: string): Signal;
}
const Events: EventsService;

/** Blow things up from a server script: damage that fades with distance, a shove for loose props and players, and a visible, audible blast. The damage goes through the same path weapons use, so armor, the shield, team friendly fire and the Damaged and Died signals all apply (a death credits the attacker). Everything happens on the server; there is nothing for a client script here. */
interface ExplosionsService {
	/** Explode at position (centimeters). Everything alive or loose within Radius is hurt and pushed, and the call returns how many things were hurt. options: Radius (centimeters, 500 by default; 10 to 5000), Damage (at the center, 100 by default; 0 to 1000000), InnerRadius (full damage out to here, 0 by default), Falloff (how damage drops from InnerRadius to 0 at Radius: 0 is full damage everywhere, 1 drops in a straight line, the default, and 2 or more drops faster), DamageType (the tag Damaged and Died report, "Explosion" by default; your own tag works), Attacker (the Player who gets the kill, and whose team friendly fire protects; their own blast hurts them too, which makes rocket jumps; leave it out for the world), Impulse (the speed in centimeters per second a loose physics prop at the center is given, fading with distance; 800 by default, 0 for none; the weight of the prop does not matter), Ragdoll (true by default: a player in the blast is thrown down and gets up again after RagdollSeconds, 2 by default; with false only a heavy hit throws them), LineOfSight (true by default: nothing behind a wall or a hill is touched; false makes the blast reach through walls), Effect (the look of the blast: "None", "Small", "Medium" (the default), "Large" or "Dirt") and Sound (true by default). At most 30 explosions a second, exploding projectiles counted too (past it a projectile still hurts, without the look and sound). A player riding in a car is shielded by its body. NPCs take the damage like players do. Dimension (1.113, a whole number, see Player.Dimension): the only dimension it hurts, pushes and shows in; without it the Attacker's, and with no Attacker every dimension's. Example: Explosions:Create(barrel.Position, {Radius = 600, Damage = 80, Attacker = player}) (server only) */
	create(position: Vector3, options?: { radius?: number | undefined; damage?: number | undefined; innerRadius?: number | undefined; falloff?: number | undefined; damageType?: string | undefined; attacker?: Player | undefined; impulse?: number | undefined; ragdoll?: boolean | undefined; ragdollSeconds?: number | undefined; lineOfSight?: boolean | undefined; effect?: string | undefined; sound?: boolean | undefined; dimension?: number | undefined }): number;
}
const Explosions: ExplosionsService;

/** Functions a package publishes for other scripts on the same side to call, in any language. A call runs right away and gives back one answer (return a table for more). Exports can't wait. */
interface ExportsService {
	/** The functions this package has published: Exports:Get("QBCore").AddMoney(player, "cash", 5). Looked up each time you call, so it keeps working across the package's reloads. Export names are exact. */
	get(packageName: string): Record<string, (...args: any[]) => any>;
	/** The functions the place's own scripts have published. */
	getPlace(): Record<string, (...args: any[]) => any>;
	/** True when this package has published at least one export (so it is running) and, if you give a name, has published that export. */
	has(packageName: string, name?: string): boolean;
	/** Publish a function under this name. It is filed under your own package (the place's own scripts count as the place), so nobody else can set or replace it, and it is removed when your script stops or reloads. Call it from a script that runs by itself, not from a module, before it first waits. */
	set(name: string, handler: (...args: any[]) => any): void;
}
const Exports: ExportsService;

/** Outbound HTTP from server scripts (server only): call your own backend, a webhook, any public web service. Players' games never make these requests. Private and internal addresses are always refused. */
interface HttpService {
	/** Whether outbound HTTP works on this server: false when the server's operator turned it off, so a place can do without it quietly. (server only) */
	isAvailable(): boolean;
	/** JSON text as a value: objects become tables with string keys, arrays become lists, null becomes nil. Raises an error when the text isn't valid JSON. */
	jsonDecode(text: string): any;
	/** A value as JSON text. Accepts nil, booleans, finite numbers, strings, and tables (a list becomes an array, anything else an object), nested up to 32 deep. Raises an error for anything else. Luau has no JSON of its own; JS and Python have JSON and json. */
	jsonEncode(value: any): string;
	/** Send an HTTP request and get a Signal that fires once with the result: call :Wait() on it straight away, or :Once(handler). options.url is required (http:// or https://, port 80, 443 or 1024 and up); method is GET (default), POST, PUT, PATCH or DELETE; headers is a table of strings; body is text (UTF-8) or bodyBase64 is binary (up to 2 MiB, not with GET); timeout is 1 to 60 seconds (default 30); followRedirects (default true) follows up to 5 redirects, each one re-checked; responseType is "text" (default) or "base64". Option keys can be spelled any way (followRedirects, follow_redirects); a key that is not on this list raises bad_request. The result is {ok, status?, headers?, body?, url?, error?, code?}: ok is true only for a 2xx answer, a 404 or 500 still has its status and body with code "http_status", and a request that failed after sending has ok = false and a code such as dns_failed, blocked_address, connect_failed, tls_failed, timeout, too_many_redirects, redirect_blocked or response_too_large. A request refused before sending raises an error that starts with its code (bad_url, blocked_address, blocked_port, bad_header, bad_request, body_too_large, too_many_requests, rate_limited, bandwidth_limited or disabled): catch it with pcall (Luau) or try (JS, Python). A server may run 16 requests at once with 128 more waiting, about 600 a minute, 16 MiB sent and 128 MiB received a minute. Mantle logs the host, port, status and sizes of each request, never its path, headers or bodies. Keep API keys out of your script text: a server script's source is private to its owner, but keys you can rotate belong in Secrets (Secrets:Get). (server only) */
	requestAsync(options: { url: string; method?: string | undefined; headers?: Record<string, string> | undefined; body?: string | undefined; bodyBase64?: string | undefined; timeout?: number | undefined; followRedirects?: boolean | undefined; responseType?: string | undefined }): Signal<[{ ok: boolean; status?: number | undefined; headers?: Record<string, string> | undefined; body?: string | undefined; url?: string | undefined; error?: string | undefined; code?: string | undefined }]>;
}
const Http: HttpService;

/** The local player's keys, mouse buttons and gamepad buttons, and their sticks, triggers and mouse wheel as axes (client only). Mantle's own controls (the menu, chat, voice, movement, the Backpack and Tool keys) can never be bound or read. Keys are heard during a Pointer hold and silent under a modal UI, on Mantle's own screens and while a text box has focus. BindAction's keys are fixed; for keys the player can change in Settings, use RegisterControl. */
interface InputService {
	/** The player changed a key in Settings > Controls, or switched between keyboard and gamepad (client only). Redo any prompt you built from UI:ActionLabel. Prompt nodes with an Action redraw by themselves. Example: Input.ControlLabelsChanged:Connect(function() hint.Text = "Press " .. UI:ActionLabel("OpenPanel") end) (client only) */
	readonly controlLabelsChanged: Signal<[]>;
	/** Call callback when the player presses one of keys (phase "Began"), when they let go (phase "Ended"), and when a hold is cut short (phase "Canceled"); key is the name of the key that did it. keys lists 1 to 4 names such as {"Q", "ButtonY"}: letters, "0" to "9", "F1" to "F10", "Tab", "MouseLeft", "MouseRight", "MouseMiddle", "MouseButton4", "MouseButton5", "ButtonA", "ButtonB", "ButtonX", "ButtonY", "ButtonL1" and "ButtonR1". A key Mantle uses for its own controls is an error; GetBindableKeys lists the free ones. Binding a name again replaces that action. The key still does anything Mantle does with it (F and ButtonY also enter and leave cars). Nothing is heard while a modal UI is up, while one of Mantle's own screens has the player (the game menu, chat, the developer console, discovery, the default inventory screen, or an avatar editor that froze the character), or while a text box has focus. Keys are heard during a Pointer hold, so a key can turn picking off. The player closes a modal UI with Esc, with Start on a pad, or with a button in it, so a key cannot close it. "Ended" always means the player really let go. A key held when any of these starts, when a Pointer hold starts, when the character is knocked down or dies, or when the window loses focus gets "Canceled" instead, and its later release is not reported. So open a panel on "Began", and stop anything you do while a key is held on "Ended" or "Canceled". (client only) */
	bindAction(name: string, keys: (string)[], callback: (phase: string, key: string) => void): void;
	/** Call callback when one of axes moves, at most once a frame per axis; axis is the name of the one that moved. axes lists 1 to 4 of "LeftStickX", "LeftStickY", "RightStickX", "RightStickY" (-1 to 1, right and up positive, 0 inside the stick's dead zone), "LeftTrigger", "RightTrigger" (0 to 1), "MouseWheel" (the notches scrolled that frame, up positive; heard only on frames it moves) and, since 1.113, "MouseX" and "MouseY" (how far the mouse moved that frame, right and up positive, heard only on frames it moves). MouseX and MouseY are the mouse's movement as Mantle's own view reads it (0.07 per mouse count) times the player's own mouse sensitivity, and MouseY is flipped when the player inverts the mouse, so multiplying by one number turns a script camera the way Mantle's own view turns for that player (Mantle's view on foot turns about 2.5 degrees per unit). MouseX and MouseY read 0 while the mouse cursor is showing (a Pointer hold, a UI with a cursor): the game only gets mouse movement while it has the mouse. RightStickY is likewise flipped when the player inverts the stick. The mouse and the right stick are Mantle's look, but every place can read them: reading only watches. Any other stick or trigger whose movement is one of Mantle's own controls is an error; GetBindableAxes lists the free ones. A trigger Mantle uses as a button (fire, aim) can still be read here: the button keeps working, and no script can bind it as a key. Binding a name again replaces that binding; axis bindings and BindAction's actions have separate names. The control still does anything Mantle does with it (the mouse wheel also steps Mantle's camera in and out, the mouse and right stick still turn Mantle's view). Example, an orbit camera: yaw = yaw + value * 2.5 in a binding on {"MouseX"}; a stick calls back only when its push changes, so for the pad read Input:GetAxis("RightStickX") every frame and add it times a turn rate times the frame time. Everything reads 0 while input is silent: under a modal UI, on one of Mantle's own screens, or while a text box has focus (see BindAction). The sticks, triggers and wheel are heard during a Pointer hold. (client only) */
	bindAxis(name: string, axes: (string)[], callback: (value: number, axis: string) => void): void;
	/** Where axis is right now, by the names BindAxis takes, as its callbacks last heard it: "MouseWheel" reads the notches of the last frame, and "MouseX" and "MouseY" (1.113) the mouse's movement in the last frame, 0 once it stops or while the cursor shows. 0 while input is silent (see BindAction). An axis that is part of Mantle's own controls is an error, except the mouse and right stick, which every place can read. (client only) */
	getAxis(axis: string): number;
	/** Every axis name this place can bind: the names BindAxis takes, minus the sticks and triggers whose movement Mantle uses for its own controls. A trigger Mantle uses only as a button (fire, aim) is listed, and so are the mouse ("MouseX", "MouseY") and the right stick, which are always listed. (client only) */
	getBindableAxes(): (string)[];
	/** Every key name this place can bind: the names BindAction takes, minus Mantle's own controls. (client only) */
	getBindableKeys(): (string)[];
	/** Whether the player is holding the named control right now, on whichever key or pad button they chose. Always false while input is silent (see BindAction), and false at once for a control whose hold was canceled. False for a name nobody registered. (client only) */
	isControlDown(name: string): boolean;
	/** Whether the player is holding key down right now, by the same names BindAction takes. Always false while input is silent (a modal UI, one of Mantle's own screens, a text box with focus; see BindAction), and false at once for a key whose hold was canceled. True during a Pointer hold. A key Mantle uses for its own controls is an error. (client only) */
	isKeyDown(key: string): boolean;
	/** Register a control the player can change in Settings > Controls, under "This place", and call callback when they press it (phase "Began"), let go of it ("Ended") or have the hold cut short ("Canceled"); control is name. name is 1 to 64 letters, digits and underscores and is the id the player's choice is saved under, for this place only, on their account: renaming a control loses their choice, and "Fire" and "fire" are one control. options.Label is what Settings shows (the name if left out, at most 64 characters). Since 1.121: options.Icon is an image (an "ast_" id from the place's asset library) for a button that stands for the control, and options.Show says where such a button goes on a device that draws one: "Main" on screen first, "More" always behind the More button, "Hidden" none. Left out, the first controls registered go on screen while there is room and the rest behind More. options.Keyboard is the default key or mouse button, a name BindAction takes. options.Gamepad is the default pad button and is required: "ButtonY", or one of "Back+ButtonB", "Back+ButtonL1", "Back+DPadUp", "Back+DPadDown", "Back+DPadLeft", "Back+DPadRight" (a Back chord only fires with Back held). A key Mantle uses for its own controls is an error, and the player can never move a control onto one either. Keyboard and pad together are one control: holding both gives one "Began" and one "Ended" when the last is up. Registering a name again from the same script replaces its callback and settings. Two scripts registering one name share one row: the first definition is the one players see, and a different one logs a warning. A place can hold 64 controls and a script 32. Controls are heard and silent exactly as BindAction's keys are (see BindAction): a control that opens a modal UI cannot close it, and "Ended" always means the player really let go. The key may be one BindAction also uses: both fire. IsKeyDown still tells whether a physical key is held, whatever a control is on; use IsControlDown to follow the player's choice, and UI:ActionLabel(name) for the key to show. Axes cannot be changed by the player: register two controls instead. Example: Input:RegisterControl("OpenPanel", {Label = "Open panel", Keyboard = "U", Gamepad = "Back+ButtonB"}, function(phase) if phase == "Began" then togglePanel() end end) (client only) */
	registerControl(name: string, options: { label?: string | undefined; keyboard: string; gamepad: string; icon?: string | undefined; show?: string | undefined }, callback: (phase: string, control: string) => void): void;
	/** Remove the action this script bound under name. Returns false when it has none by that name. A script's actions also go away by themselves when it stops. (client only) */
	unbindAction(name: string): boolean;
	/** Remove the axis binding this script made under name. Returns false when it has none by that name. A script's axis bindings also go away by themselves when it stops. (client only) */
	unbindAxis(name: string): boolean;
	/** Stop this script listening to the control it registered under name. Returns false when it has none by that name. The row leaves Settings when no script is listening; the player's choice stays saved for when it comes back. A script's controls also go away by themselves when it stops. (client only) */
	unregisterControl(name: string): boolean;
}
const Input: InputService;

/** Let players walk up to an object and act on it with a key press, and hear when they do. A place can mark an object interactable itself; here a script makes one, changes what players can do to it, and reacts. The server decides everything: change things and listen to Interacted on the server. The client events are for the local player and only for effects such as a sound or a glow. */
interface InteractionService {
	/** The local player let go of a hold or mash, or its progress drained away, or the part stopped being usable (client only; for effects). A hold or mash that finishes fires Interacted on the server instead. (client only) */
	readonly canceled: Signal<[entity: Entity, part: string, action: string]>;
	/** A player used one of the entity's options (server only). part is the id of the part they used ("" for the object as a whole) and action is "Primary" or "Secondary". A hold or mash fires it once, when it is finished. This is the event that counts: it is checked on the server, so a player out of range, behind a wall or on cooldown never gets here. Connect to it, check which entity it is, and do what the use should do. (server only) */
	readonly interacted: Signal<[entity: Entity, player: Player, part: string, action: string]>;
	/** How far the local player's hold or mash has got, 0 to 1, as it changes (client only; for effects such as a rising sound). (client only) */
	readonly progress: Signal<[entity: Entity, part: string, action: string, progress: number]>;
	/** The local player's aim came onto a part of an interactable entity and its prompt appeared (client only; for effects, not for changing the game). (client only) */
	readonly selected: Signal<[entity: Entity, part: string]>;
	/** The local player began holding or mashing an option (client only; for effects). (client only) */
	readonly started: Signal<[entity: Entity, part: string, action: string]>;
	/** The local player's aim left a part, or it stopped being usable (client only; for effects). (client only) */
	readonly unselected: Signal<[entity: Entity, part: string]>;
	/** Make the entity not interactable any more, for everyone: no prompt, no key. SetOptions makes it interactable again with the options you give. (server only) */
	remove(entity: Entity): void;
	/** Change how the entity's prompt looks, for everyone. Only the fields you give change. Style is "Default" (the key and text of each option, stacked), "Balanced" (a panel with the Title on top and the options under it) or "Informative" (like Balanced, with the Description beside the options and an accent line); Balanced and Informative need a Title and show as Default without one. Title is up to 80 characters, Description up to 200, and AccentColor is "#RRGGBB". (server only) */
	setDisplay(entity: Entity, display: { style?: string | undefined; title?: string | undefined; description?: string | undefined; accentColor?: string | undefined }): void;
	/** Turn one option of the entity off or back on, for everyone. action is "Primary" or "Secondary", the input the option uses. Turning an option on also ends its cooldown early. An option with AfterUse "OneShot" that was used stays used. Pass a part's id for an object with several parts; leave it out for the object as a whole. (server only) */
	setEnabled(entity: Entity, action: string, enabled: boolean, part?: string): void;
	/** Make the entity interactable and set what players can do to it, for everyone. options is a list of at most two tables, one for each input: Key ("Primary" by default, or "Secondary"), Text (what the prompt says beside the key, such as "Open door"; leave it out to show the key alone), HoldSeconds (hold the key this long; 0 is a tap), PressCount (mash the key this many times instead; wins over HoldSeconds), PressDrainPerSecond (how fast a mash's progress drains, 0 to 10), AfterUse ("None", "DisableUntilEnabled", "Cooldown" or "OneShot") and CooldownSeconds (needed above 0 for "Cooldown"). Pass a part's id to change only that part of an object the place gave several parts; leave it out for the object as a whole. An empty list leaves the object with nothing to do. Example: Interaction:SetOptions(door, {{Key = "Primary", Text = "Open door"}}) (server only) */
	setOptions(entity: Entity, options: ({ key?: string | undefined; text?: string | undefined; holdSeconds?: number | undefined; pressCount?: number | undefined; pressDrainPerSecond?: number | undefined; afterUse?: string | undefined; cooldownSeconds?: number | undefined })[], part?: string): void;
	/** Set how close a player must stand to the entity, in centimeters, for the prompt to show and the key to work. Clamped to 50..5000. A place's default is 250. (server only) */
	setRange(entity: Entity, range: number): void;
	/** Make one option of the entity unusable for this many seconds (up to 3600), for everyone, as if it had just been used with AfterUse "Cooldown". action is "Primary" or "Secondary". SetEnabled ends it early. Pass a part's id for an object with several parts; leave it out for the object as a whole. (server only) */
	startCooldown(entity: Entity, action: string, seconds: number, part?: string): void;
}
const Interaction: InteractionService;

/** Inventories: a player's slots of stacked items, held, checked and saved by the server, with a ready-made screen or none (Screen = "script", for a place that draws its own). Nothing is on unless a script calls Start. Results are "ok" or why not: "not_started", "not_loaded", "unknown_item", "full", "too_heavy", "not_enough", "no_entry", "bad_slot", "slot_taken", "too_large", "no_box", "box_busy", "save_failed", or the text a hook gave. Slots count from 1. Server calls change state; client calls only read the local player's copy or send a request the server checks. */
interface InventoryService {
	/** The local player's open box closed (they closed it, walked away, or it was removed). (client only) */
	readonly boxClosed: Signal<[]>;
	/** The server opened a box for the local player (Inventory:OpenBox, or a bag they used): the Entity it is attached to, or the WorldItem of a bag. A "script" screen draws it from GetBox. Fires for a "default" screen too. (client only) */
	readonly boxOpened: Signal<[box: Entity | WorldItem]>;
	/** A box's entity was destroyed: the box is detached and its saved key deleted, and its entries come here so the script can drop or move them. A server shutting down never fires it. (server only) */
	readonly boxRemoved: Signal<[entity: Entity, entries: ({ id: string; item: string; count: number; slot: number; data?: Record<string, any> | undefined; loadout?: Record<string, any> | undefined; toolId?: string | undefined; uses?: number | undefined })[]]>;
	/** An entry was added, resized, moved, changed or removed; entryId is its id. Fires on the server once the change has taken effect. (server only) */
	readonly changed: Signal<[target: Player | Entity | WorldItem, entryId: string]>;
	/** The built-in inventory screen closed. (client only) */
	readonly closed: Signal<[]>;
	/** The player's saved inventory can't be read (it is damaged, or a newer Mantle wrote it). It is kept as it was: the player starts this visit with an empty inventory that works but is not saved, moves between it and a saved box return "save_failed", and Mantle tells the player. Fires on the server just before Loaded, so a script can hold back a starter kit or anything else that counts on an empty inventory meaning a new player. Example: Inventory.LoadFailed:Connect(function(player) warn(player.Name .. "'s saved items can't be read") end) (server only) */
	readonly loadFailed: Signal<[player: Player]>;
	/** The player's saved inventory is in (it arrives a moment after Start). Before it fires, changes return "not_loaded" and the screen shows "Loading...". (server only) */
	readonly loaded: Signal<[player: Player]>;
	/** The local player's inventory changed (an entry, the slots or the weight), at most once a frame. Redraw from GetLocal. (client only) */
	readonly localChanged: Signal<[]>;
	/** The built-in inventory screen opened for the local player (the key, a box opening, or Inventory:Open). (client only) */
	readonly opened: Signal<[]>;
	/** Puts items in: fills existing stacks first (those with equal Data), then empty slots. Returns {Result, Added}: Result is "ok" when all of count went in, otherwise why not ("full", "too_heavy", ...) and Added is how many did go in. Data is the script's own table (booleans, numbers, strings and vectors, nested 2 deep, up to 1 KB) and a stack only merges with entries whose Data is equal. Loadout is a weapon's upgrades ({attachments, stats, color, round, ammo}, up to 1 KB), kept apart from Data; ammo is {magazine, reserve}, what a gun or bow has left, and left out means full. uses is a part-used consumable's uses left, as an entry's Uses gives it (left out or 0: unused). (server only) */
	add(target: Player | Entity | WorldItem, item: string, count: number, data?: Record<string, any> | undefined, loadout?: Record<string, any> | undefined, uses?: number | undefined): { result: string; added: number };
	/** A WorldItem that is a bag (WorldItems:SpawnBag) already is a box: its stacks are the box's entries, a player who uses it opens the same screen, and the same calls and hooks work on it. Attach on a bag only sets how it looks and who may open it: Slots (up to 40, a bag starts with one per stack), MaxWeight, Name and Owner; it has no Save option, because the world save keeps a bag's stacks. A bag whose last stack is taken leaves the world. The rest of this is for an Entity. Turns an entity into a storage box: an inventory that belongs to the entity. Slots (1 to 120, default 20), MaxWeight (kg; none by default), Name (up to 32 characters, shown on the screen), Owner (a Player: only they may open it). Save is a key (1 to 64 of A-Z, a-z, 0-9, _ and -): the box's contents are then saved in the place's world DataStore under the reserved key mantle.box.<key>, shared by every server of the place, so one key is one box everywhere. A place can have 256 saved boxes (they count toward the world scope's 1024 keys) and a server 512 attached ones. Attach again from Placing:OnPiecesLoaded with the same Save key and the contents come back. If the place already has 256 saved boxes the box works for the session but is not saved (logged), and Attach itself fails when the world's data is already known to be at the limit; a box whose saved contents were written by a newer game is never written over or deleted. The saved contents arrive a moment after Attach; until then the box returns "not_loaded". Every inventory call takes the box's Entity where it takes a Player. (server only) */
	attach(entity: Entity | WorldItem, options?: { slots?: number | undefined; maxWeight?: number | undefined; name?: string | undefined; owner?: Player | undefined; save?: string | undefined } | undefined): void;
	/** Empties the inventory of every defined item and returns how many entries went. Saved items nobody defines any more stay. (server only) */
	clear(target: Player | Entity | WorldItem): number;
	/** Closes the built-in inventory screen. Returns "ok", or "not_started" when it was not open. (client only) */
	close(): string;
	/** Closes the box the player has open, if any. (server only) */
	closeBox(player: Player): void;
	/** How many of an item the inventory holds, in all its stacks (0 when it has none or is not started). (server only) */
	count(target: Player | Entity | WorldItem, item: string): number;
	/** Takes the box off the entity and hands its entries to the script, and deletes the box's saved key (the key is kept, holding only them, while the box has items no script has defined). Fails while a saved box's contents have not loaded yet. On a bag it hands the stacks over and removes the bag from the world. (server only) */
	detach(entity: Entity | WorldItem): ({ id: string; item: string; count: number; slot: number; data?: Record<string, any> | undefined; loadout?: Record<string, any> | undefined; toolId?: string | undefined; uses?: number | undefined })[];
	/** Drops an entry, or count of it, into the world as a world item (WorldItems:DropFromPlayer): 80 cm in front of the player, with the entry's Data, Loadout and uses left, owned by the player (no lock), lasting as long as the item's Lifetime says. An equipped weapon is put away first and its entry's loadout is what lies in the world. Returns "ok" or why not: "no_entry", "not_enough", "no_character" (no body to drop from), "drop_failed" (the drop rate, or the place holds 2,000 world items none of which has a timer), "not_on_foot" (a driver cannot put a weapon away), "no_world_items". This is the script's own call: OnDropping is asked only for a player's own drop (the screen's Drop button or key, the Drop-weapon key, RequestDrop). (server only) */
	drop(player: Player, entryId: string, count?: number | undefined): string;
	/** Puts a weapon entry on the player's Backpack hotbar: the item's stored weapon is granted (as Backpack:Grant does) and its Tool id is recorded on the entry. Returns {Result, ToolId}: Result is "ok" or why not ("not_weapon" for an item defined without Weapon, "backpack_full" when the Backpack has no room, "equipped" when it already is, "no_character" with no character to give it to, "no_entry", "not_started", ...). The entry keeps its slot and its weight still counts; the entry's Loadout is put on the weapon, and a consumable arrives with the uses it has left. The player's own request (RequestEquip) runs OnMoving first (Action "equip"); this call does not. The weapon stays in the inventory until it is unequipped: Remove, RemoveEntry and Clear take its Tool off the hotbar too (while the player is driving, the Tool is taken off as soon as they are on foot again). A thrown weapon that someone else picks up, is lost with its thrower or is used up by the throw takes its entry with it. A weapon a script gave with Backpack:Grant directly is not in the inventory. (server only) */
	equip(player: Player, entryId: string): { result: string; toolId?: string | undefined };
	/** The box the local player has open: its Entity (or, for a bag lying in the world, its Bag as a WorldItem), Name, slots, MaxWeight (nil when there is no limit), weight (kg) and entries in slot order. A box's entry ids start with "b" ("b12"), the player's own with "e". nil while no box is open. LocalChanged fires when the box changes too. (client only) */
	getBox(): { entity?: Entity | undefined; bag?: WorldItem | undefined; name?: string | undefined; slots: number; maxWeight?: number | undefined; weight: number; entries: ({ id: string; item: string; count: number; slot: number; data?: Record<string, any> | undefined; loadout?: Record<string, any> | undefined; toolId?: string | undefined; uses?: number | undefined })[] } | undefined;
	/** The entries, in slot order: {Id, Item, Count, Slot, Data?, Loadout?, ToolId?, Uses?}. Id is a stable entry id ("e12"). ToolId is set while the entry is equipped on the Backpack hotbar, and Uses is a consumable's uses left once it has been used. Empty when the inventory is not started or not loaded. (server only) */
	getEntries(target: Player | Entity | WorldItem): ({ id: string; item: string; count: number; slot: number; data?: Record<string, any> | undefined; loadout?: Record<string, any> | undefined; toolId?: string | undefined; uses?: number | undefined })[];
	/** One entry, or nil when there is none with that id. (server only) */
	getEntry(target: Player | Entity | WorldItem, entryId: string): { id: string; item: string; count: number; slot: number; data?: Record<string, any> | undefined; loadout?: Record<string, any> | undefined; toolId?: string | undefined; uses?: number | undefined } | undefined;
	/** The local player's inventory: its slots, MaxWeight (nil when there is no limit), the weight now (kg), whether the saved inventory has arrived, Screen ("default" or "script"), CanCombine (the place defines a hidden recipe, so there is something to find by combining; the default screen shows its Combine tab only then) and the entries in slot order. nil while no inventory is started for the local player. A place that draws its own screen reads everything it needs from here. (client only) */
	getLocal(): { slots: number; maxWeight?: number | undefined; weight: number; loaded: boolean; screen: string; canCombine: boolean; entries: ({ id: string; item: string; count: number; slot: number; data?: Record<string, any> | undefined; loadout?: Record<string, any> | undefined; toolId?: string | undefined; uses?: number | undefined })[] } | undefined;
	/** Whether the inventory holds at least count of an item. (server only) */
	has(target: Player | Entity | WorldItem, item: string, count: number): boolean;
	/** Moves an entry, or count of it, to a slot (from 1). An empty slot takes it (a smaller count splits the stack). A stack of the same item and Data takes what fits, and an entry that does not merge swaps places with it (a split cannot: "slot_taken"). (server only) */
	move(target: Player | Entity | WorldItem, entryId: string, slot: number, count?: number | undefined): string;
	/** Called on the spot before a player drops an entry into the world. Return false (and a reason) to refuse it; a handler that errors refuses it too. Drops arrive with world items. (server only) */
	onDropping(handler: (info: { player: Player; entryId: string; item: string; count: number }) => any): Connection;
	/** Called on the spot before a player's own move or split goes through (the handler may not wait). Return false to refuse it, and as a second value the reason the player sees (Luau: return false, "Locked"; any language: return the reason text on its own). A handler that errors refuses it too ("the place's script failed"). Action is "move", "split" or "transfer" (between the player and a box: Box is the box's Entity, ToBox says which way), or (1.84) "sort" (the player asked to sort their inventory, or the box they have open when Box is set; EntryId and Item are empty and Count is 0). Raised for the player's own requests, not for the script's own Move and Transfer calls. (server only) */
	onMoving(handler: (info: { player: Player; action: string; entryId: string; item: string; count: number; slot?: number | undefined; toPlayer?: Player | undefined; box?: Entity | undefined; toBox?: boolean | undefined }) => any): Connection;
	/** Opens the built-in inventory screen (Screen = "default") for the local player: gameplay input stops and the cursor shows. Returns "ok", or why not: "not_started" when no inventory is started for them, "script_screen" when their Screen is "script" (a place that draws its own screen shows that instead), "busy" (the settings drawer, the chat box, the avatar editor or the front end has the player). The inventory key, I or Back + X on a gamepad, does the same. (client only) */
	open(): string;
	/** Opens a box (an Entity's, or a bag's) for a player, beside their own grid on the default screen, or fires Inventory.BoxOpened on their client when their Screen is "script". Returns "ok" or why not: "not_started", "not_loaded", "no_box", "not_owner" or "too_far" (the player must be within 300 cm). The box closes by itself when the player walks past 400 cm. Only a player who has a box open is sent its contents. One box is open at a time. (server only) */
	openBox(player: Player, entity: Entity | WorldItem): string;
	/** Takes count of an item out, all or nothing ("not_enough" and nothing changes when the inventory holds fewer). Smaller stacks go first. (server only) */
	remove(target: Player | Entity | WorldItem, item: string, count: number): string;
	/** Takes count out of one entry, or the whole entry when count is left out. (server only) */
	removeEntry(target: Player | Entity | WorldItem, entryId: string, count?: number | undefined): string;
	/** Asks the server to close the box the local player has open. Returns "sent", or "no_box" when none is open. (client only) */
	requestCloseBox(): string;
	/** Asks the server to drop an entry, or count of it, into the world (the default screen's Drop button and key do this). Returns "sent" or why nothing was sent; the server decides (OnDropping may refuse it, with its reason shown as a toast) and LocalChanged follows when it has. (client only) */
	requestDrop(entryId: string, count?: number | undefined): string;
	/** Asks the server to put a weapon entry on the Backpack hotbar. Returns "sent" or why nothing was sent; the server decides (OnMoving may refuse it, Action "equip", and a full Backpack refuses it with "Backpack full") and LocalChanged follows when it has. (client only) */
	requestEquip(entryId: string): string;
	/** Asks the server to move an entry, or count of it, to a slot (from 1), as dragging it would. Returns "sent" or why nothing was sent; the server decides (and OnMoving may refuse) and LocalChanged follows when it has. (client only) */
	requestMove(entryId: string, slot: number, count?: number | undefined): string;
	/** Asks the server to sort the player's own inventory, or the box they have open when box is true (see Sort). Returns "sent" or why nothing was sent ("no_box" when box is true and none is open). The server checks the 300 cm range and the box's Owner as it does for a move, runs OnMoving with Action "sort" (Box is set when a box is being sorted), and LocalChanged follows. (client only) */
	requestSort(box?: boolean | undefined): string;
	/** Asks the server to split count off an entry (half, rounded down, when left out) into the first empty slot. Returns "sent" or why nothing was sent. (client only) */
	requestSplit(entryId: string, count?: number | undefined): string;
	/** Asks the server to move an entry, or count of it, between the player's inventory and the box they have open: an entry of the player's ("e12") goes into the box, an entry of the box ("b12") comes out to the player. Returns "sent" or why nothing was sent ("no_box" when none is open). The server checks the 300 cm range and the box's Owner on every request, runs OnMoving (Action "transfer") and decides. (client only) */
	requestTransfer(entryId: string, count?: number | undefined): string;
	/** Asks the server to take a weapon entry off the Backpack hotbar. Returns "sent" or why nothing was sent; the server decides (OnMoving may refuse it, Action "unequip") and LocalChanged follows when it has. (client only) */
	requestUnequip(entryId: string): string;
	/** Replaces an entry's Data (nil clears it). The whole stack takes it. (server only) */
	setData(target: Player | Entity | WorldItem, entryId: string, data: Record<string, any> | undefined): string;
	/** Replaces the weapon upgrades stored on an entry that is not equipped (nil clears them). The whole loadout is replaced: one with no ammo key gives a full gun or bow the next time it is equipped. This only stores them; the weapon upgrades (Backpack:GetLoadout and ApplyLoadout) do the checks. (server only) */
	setLoadout(target: Player | Entity | WorldItem, entryId: string, loadout: Record<string, any> | undefined): string;
	/** Tidies an inventory in one step: stacks of the same item that can merge are merged (same Data, Loadout and uses left, none of them equipped, up to the item's Stack: the biggest stack fills first, so the entries that stay keep their ids), what is left is ordered by the item's Category, then its Name, then count (biggest first) with items that have no Category last, and packed from slot 1. An equipped weapon is moved like the rest and stays equipped. Items nobody defines keep their slots. It never adds or splits an entry, so it cannot fail for room or weight. Returns "ok" or why not ("not_started", "not_loaded", "box_busy" for a box whose move is still being saved). Changed fires for every entry that moved or merged. A script's own call is not asked of OnMoving. (server only) */
	sort(target: Player | Entity | WorldItem): string;
	/** Gives one player an inventory. Slots (1 to 120, default 24). MaxWeight (kg; none by default) caps what the items weigh. Screen is "default" (Mantle's inventory screen, opened with I or Back + X) or "script" (no screen and no keys: the place's client scripts draw their own from GetLocal and the Request calls). Save (default true) keeps the items across sessions; false keeps them for this session only. A second Start changes the options and keeps the items; lowering Slots below what is used keeps every entry and only stops new ones. Save can't be changed on an inventory that is running (Start with the other value is an error: Stop it first); Stop then Start with the other Save starts the inventory over (items saved earlier are not touched). The saved inventory arrives a moment after Start: until Inventory.Loaded fires, changes return "not_loaded". (server only) */
	start(player: Player, options?: { slots?: number | undefined; maxWeight?: number | undefined; screen?: string | undefined; save?: boolean | undefined } | undefined): void;
	/** Closes the player's inventory screen and stops changes. The items stay saved and come back on the next Start. (server only) */
	stop(player: Player): void;
	/** Moves an entry, or count of it, from one inventory to another (a player's or a box's Entity), all or nothing ("full" or "too_heavy" when the other cannot take it). Both sides are saved at once. Range and Owner are not checked here: this is the script's own call. A move between a player and a box that is saved is settled by the box's save: Transfer returns "ok" once it has started, the items reach their new place when the backend has the box, and if the save is refused (another server changed the box, or the place is at its saved-data limit) the move is undone and Changed fires again. Until then the box returns "box_busy" for any change. A move between two saved boxes works the same way (the first box is written without the items, then the second with them; if the second is refused the items go back into the first). Because "ok" can still be undone, a script must not pay out, unlock or count anything on the "ok": do it from Inventory.Changed of the box, which fires once the move has landed (a player's own side of a move into a box shows at once, and is given back if the move is undone; a shop that charges on "ok" can be left having charged for a move that was undone). A box past the place's saved-box limit or without Save has no write to wait for: its moves are final at once. (server only) */
	transfer(from: Player | Entity | WorldItem, to: Player | Entity | WorldItem, entryId: string, count?: number | undefined): string;
	/** Takes an equipped entry's Tool off the hotbar (Backpack:Remove). The entry keeps its slot, and what the weapon carries is read back into it first: its Loadout (attachments, stats, color, round, and the ammo a gun or bow has left when it is not full) and a consumable's uses left. Returns "ok", "not_equipped", "no_entry", "not_on_foot" (the Tool is on a character the player is not controlling, such as one driving: nothing changes until they are back) or "thrown" (the weapon is out of their hands), ... (server only) */
	unequip(player: Player, entryId: string): string;
}
const Inventory: InventoryService;

/** The items of this place: what a creator's server script defines once, at startup, so inventories, recipes and world items can name them. Define is server only; Get and List work on both sides, from the definitions the server sent. */
interface ItemsService {
	/** Defines an item, or replaces the one with that Id. Id (1 to 48 of a-z, 0-9 and _) is the id saves, recipes and world items use. Name is up to 48 characters and Description up to 200. Icon is an ast_ image id from the place's library; without one the slot shows the name's first letter. Stack (1 to 9999, default 1) is how many fit in one slot. Weight (0 to 1000 kg, two decimals, default 0) counts against an inventory's MaxWeight. Category (up to 24 characters) groups items on the screen. Tags are up to 8 strings of up to 24 characters. Weapon is the Storage name of a stored weapon (any hold, consumables included) and forces Stack to 1. A place can define 512 items. A lowered Stack keeps stacks that are already over-full until they move. Saved items nobody defines any more are kept in the save, hidden, and come back when the id is defined again. (server only) */
	define(definition: { id: string; name: string; description?: string | undefined; icon?: string | undefined; stack?: number | undefined; weight?: number | undefined; category?: string | undefined; tags?: (string)[] | undefined; weapon?: string | undefined }): void;
	/** The definition of an item, or nil when the place defines none with that id. */
	get(id: string): { id: string; name: string; description?: string | undefined; icon?: string | undefined; stack: number; weight: number; category?: string | undefined; tags?: (string)[] | undefined; weapon?: string | undefined } | undefined;
	/** Every defined item id, in the order they were first defined. */
	list(): (string)[];
}
const Items: ItemsService;

/** The built-in leaderboard panel: players press Tab (or pick Leaderboard in the game menu) to see the top 10 of one of this place's ordered stores, with each player's name and picture, and/or a table of everyone in this session with columns the scripts fill (kills, deaths, laps) (server only, but for GetStat). */
interface LeaderboardService {
	/** Add amount (a negative one takes away) to the player's number in a column and return the new value; a player without one starts from 0. Errors as SetStat does, and when the value there is text. Example: Leaderboard:AddStat(killer, "Kills", 1) (server only) */
	addStat(player: Player, column: string, amount: number): number;
	/** Take the Configure board down: players no longer see it until Configure shows a board again. The store keeps its entries. The player table (SetColumns) stays up; SetColumns({}) takes that down. (server only) */
	clear(): void;
	/** Remove every player's values in the columns the player table shows now, for a new round. The columns stay up, and each value shows a dash until it is set again. (server only) */
	clearStats(): void;
	/** Show the ordered store with this name (as DataStore:GetOrderedDataStore takes it) on the leaderboard panel: its top 10, highest first, or lowest first when options.ascending is true. Key each entry by the player's UserId and the panel shows their name and picture; any other key shows as it is. options.title (up to 32 characters, "Leaderboard" when left out) heads the panel and options.valueLabel (up to 16, "Score" when left out) heads the value column. The panel reads the store now and every 30 seconds while anyone is playing, so it trails the store by up to 30 seconds. Call it again to switch boards; one board shows at a time. (server only) */
	configure(store: string, options?: { title?: string | undefined; valueLabel?: string | undefined; ascending?: boolean | undefined } | undefined): void;
	/** The player's value in a column of the player table, or nil when they have none. Works on the server and every client, for any player. */
	getStat(player: Player, column: string): number | string | undefined;
	/** Show a table of everyone in this session on the leaderboard panel (Tab), with these columns: up to 6, each 1 to 16 characters. A player's value in a column is their stat of that name (SetStat, or player:SetAttribute with the same name), and every client sees it as soon as it changes; a player without one shows a dash. The table is sorted by options.sortBy (one of the columns; the first when left out), highest first, or lowest first when options.ascending is true; players without a value go last. options.title (up to 32 characters, "Players" when left out) heads it. The first 16 rows show (8 under the Configure board), plus the viewing player's own row when they rank lower. It shows below the Configure board when both are up, and on its own otherwise. Call it again to change the columns; an empty list takes the table down (the stats stay). Example: Leaderboard:SetColumns({"Kills", "Deaths"}, {sortBy = "Kills"}) (server only) */
	setColumns(columns: (string)[], options?: { sortBy?: string | undefined; ascending?: boolean | undefined; title?: string | undefined } | undefined): void;
	/** Set the player's value in a column of the player table: a number, or text up to 32 characters (a team, a lap time); nil removes it. It is the player's attribute of the same name, so player:GetAttribute and AttributeChanged see it too; it lasts the player's session through respawns and counts toward the attribute limits. The column doesn't have to be shown yet. Errors on a player who has left, a column name SetColumns would refuse, or any other kind of value. Example: Leaderboard:SetStat(player, "Kills", 3) (server only) */
	setStat(player: Player, column: string, value: number | string | undefined): void;
}
const Leaderboard: LeaderboardService;

/** Spawn lights at runtime (server only). Change any light through its Entity's Light members. */
interface LightsService {
	/** Spawn a light every player sees and return it as an Entity. kind is "Point", "Spot" or "Directional". props sets how it starts: Color ("#RRGGBB", white by default), Intensity (candelas, 8 by default; sun units for a directional light, where 3.5 is a clear noon sun, 10 by default; lux in an interior place), Range (cm, 1000 by default), InnerCone and OuterCone (degrees, 0 and 44 by default), Enabled, CastShadow (off by default: shadows are costly) and Rotation (a spot light points straight down and a directional light down at 45 degrees unless you give one). Numbers out of range are clamped. At most 64 spawned lights exist at once in a place; Destroy one to make room. (server only) */
	spawn(kind: string, position: Vector3, props?: { color?: string | undefined; intensity?: number | undefined; range?: number | undefined; innerCone?: number | undefined; outerCone?: number | undefined; enabled?: boolean | undefined; castShadow?: boolean | undefined; rotation?: Vector3 | undefined } | undefined): Entity;
}
const Lights: LightsService;

/** A small round lifecycle you drive yourself: start a round, end it (by calling EndRound or when its timer runs out), and read the round number and clock. The server runs it; State, Round and TimeRemaining are readable from client scripts too, for a HUD. It does not pick winners, move players or restart anything by itself: connect to RoundStarted and RoundEnded and do what your game needs. The match is Waiting before a round and between rounds, InProgress during one, and Ended after EndMatch. */
interface MatchService {
	/** The number of the current round, or of the last one while Waiting: 0 before any round has started, 1 for the first. Reset puts it back to 0. */
	readonly round: number;
	/** "Waiting" (before the first round and between rounds), "InProgress" (a round is running) or "Ended" (EndMatch was called; Reset starts over). */
	readonly state: string;
	/** Seconds left in the running round, counting down to 0, or nil when no round is running or the round has no time limit. On a client this follows the server's clock, so it can be a fraction of a second off. */
	readonly timeRemaining: number | undefined;
	/** A round ended, on the server. winner is what EndRound or EndMatch was given (nil for none, and always nil when the time ran out). reason is "Ended" (EndRound), "Time" (the round's timer ran out) or "MatchEnded" (EndMatch or Reset cut it short). (server only) */
	readonly roundEnded: Signal<[round: number, winner: string | undefined, reason: string]>;
	/** A round began (StartRound), on the server. round is its number, starting at 1. (server only) */
	readonly roundStarted: Signal<[round: number]>;
	/** State changed, on the server. Arguments are the old state, then the new one (each "Waiting", "InProgress" or "Ended"), the same order as PlayerTeamChanged. Fires after RoundStarted or RoundEnded. (server only) */
	readonly stateChanged: Signal<[old: string, new: string]>;
	/** End the whole match. A running round ends first (RoundEnded fires with reason "MatchEnded"), then State becomes Ended. Returns false when the match has already ended. (server only) */
	endMatch(winner?: string | undefined): boolean;
	/** End the running round: RoundEnded fires with winner (a team name, a player's name, anything up to 64 characters, or nil for none) and reason "Ended", and State goes back to Waiting. Returns false when no round is running. (server only) */
	endRound(winner?: string | undefined): boolean;
	/** Start over: a running round ends first (reason "MatchEnded"), then State is Waiting and Round is 0. Teams and players are not touched. (server only) */
	reset(): void;
	/** Begin the next round: Round goes up by one, State becomes InProgress, and RoundStarted fires. With seconds (up to 86400) the round ends by itself when the time is up, with reason "Time" and no winner; without, it runs until EndRound. Returns false, changing nothing, while a round is already running or after EndMatch (call Reset first). (server only) */
	startRound(seconds?: number | undefined): boolean;
}
const Match: MatchService;

/** The minimap and the full-screen map. A place switches the minimap on in its settings; a script can turn it on or off at any time and change how it sits and draws while playing. Mantle draws the map (a circle or a square, at the anchor, offset and size you set); put your own frame or labels around it with UI at the same anchor, offset and size, since both use dp. Add markers for what players should find: a marker follows an Entity, a Player, an NPC or a car (a Vehicle is an Entity) while this player's client has it, or sits at a Vector3. A server script adds markers for the players it chooses with AddMarker, and a client script adds ones only this player sees with AddLocalMarker. Players can hide the minimap in their settings: PlayerHidden and PlayerHiddenChanged tell your frame to step aside. */
interface MinimapService {
	/** True while the player's own "Show minimap" setting (Settings > Display) is off. The minimap is not drawn then, even when it is on: hide your own frame too, and show it again when PlayerHiddenChanged says false. (client only) */
	readonly playerHidden: boolean;
	/** The minimap turned on (true) or off (false): the place's starting state, or Minimap:SetEnabled (client only). (client only) */
	readonly enabledChanged: Signal<[enabled: boolean]>;
	/** The full-screen map opened (true) or closed (false), however it was opened (the player's keys or OpenFullMap) (client only). A frame of yours can step aside while it is open. (client only) */
	readonly fullMapOpenChanged: Signal<[open: boolean]>;
	/** The player hid the minimap (true) or showed it again (false) in their settings (client only). Hide your own frame around it when hidden is true. Example: Minimap.PlayerHiddenChanged:Connect(function(hidden) frame:SetVisible(not hidden) end) (client only) */
	readonly playerHiddenChanged: Signal<[hidden: boolean]>;
	/** Puts a marker on this player's map that only this player sees. The target is an Entity, a Player, an NPC or a Vector3 (a Vehicle is an Entity): a marker follows its Entity, Player or NPC while this client has it, is hidden while this client does not (a player, car or NPC out of range), and is removed when its target is destroyed. Options: Icon ("dot", "ring", "arrow", "star", "flag", "diamond", "skull", "home" or "question", or the asset id of an image uploaded with the place; "dot" by default), Color ("#RRGGBB", white by default), Label (at most 32 characters, shown on the full map only), Size (0.5 to 2, 1 by default), Visible (true by default) and OffMap ("Clamp", the default: a marker past the minimap's range is pinned to its rim as an arrow, or "Hide"). Markers can be added while the minimap is off. A client has at most 128 local markers: past that the call returns nil and a warning says why. A marker lasts until you remove it, its target is destroyed, or the script that added it stops. Example: local m = Minimap:AddLocalMarker(Vector3.new(0, 0, 0), {Icon = "flag", Color = "#E53935", Label = "Base"}) (client only) */
	addLocalMarker(target: Entity | Player | NPC | Vector3, options?: { icon?: string | undefined; color?: string | undefined; label?: string | undefined; size?: number | undefined; visible?: boolean | undefined; offMap?: string | undefined } | undefined): Marker | undefined;
	/** Puts a marker on the maps of the players you choose, and only theirs: the server sends a player nothing about a marker they are not a viewer of. viewers is "All" (every player, the default), "Team:<name>" (the players on that team now; a player who joins that team starts seeing it, one who leaves it stops, and the team must exist: Teams:Create), a Player, or a list of Players. The target is an Entity, a Player, an NPC or a Vector3 (a Vehicle is an Entity); the marker follows it on each viewer's map while that viewer's client has it, is hidden while it does not (a player, car or NPC out of range), and is removed for everyone when its target is destroyed. Options are AddLocalMarker's: Icon ("dot", "ring", "arrow", "star", "flag", "diamond", "skull", "home" or "question", or the asset id of an image uploaded with the place; "dot" by default), Color ("#RRGGBB", white by default), Label (at most 32 characters, shown on the full map only), Size (0.5 to 2, 1 by default), Visible (true by default) and OffMap ("Clamp", the default, or "Hide"). Markers show once a viewer's minimap is on. A script has at most 128 server markers: past that the call returns nil and a warning says why. A marker lasts until you remove it, its target is destroyed, or the script that added it stops. Marker:SetViewers changes who sees it later; every other Marker setter updates its viewers' maps. Example: local m = Minimap:AddMarker(flag, {Icon = "flag", Label = "Our flag"}, "Team:Red") (server only) */
	addMarker(target: Entity | Player | NPC | Vector3, options?: { icon?: string | undefined; color?: string | undefined; label?: string | undefined; size?: number | undefined; visible?: boolean | undefined; offMap?: string | undefined } | undefined, viewers?: string | Player | (Player)[] | undefined): Marker | undefined;
	/** Closes the full-screen map, if it is open. (client only) */
	closeFullMap(): void;
	/** Whether the minimap is on for this player: the place's starting state, or the last SetEnabled. It can be on and still hidden by the player (see PlayerHidden). (client only) */
	isEnabled(): boolean;
	/** Opens the full-screen map, when it may open: the minimap is on and the player has not hidden it, FullMap is true, UI:SetBuiltInHUD has not hidden "minimap" and no other screen has the player. Returns whether it is open now. The player closes it with M, Esc, B or Back + B. (client only) */
	openFullMap(): boolean;
	/** Turns the minimap on or off, whatever the place's minimap setting says; the last call wins. A client script changes its own player's minimap (leave the player out). A server script changes one player's, or everyone's now and later when player is left out. Markers can be added while it is off; they show once it is on. The picture's tiles are only downloaded the first time it is on. Example: Minimap:SetEnabled(true) */
	setEnabled(enabled: boolean, player?: Player | undefined): void;
	/** Changes how the minimap sits and draws, for this player. Name only what you want to change: Shape ("Circle" or "Square"), Anchor ("TopLeft", "TopCenter", "TopRight", "CenterLeft", "CenterRight", "BottomLeft", "BottomCenter" or "BottomRight"), Offset ({x, y} in dp from the anchor, each -1000 to 1000), Size (dp across, 96 to 512), Rim (true for Mantle's thin edge ring and the N mark, false when you draw your own frame), Rotate ("Camera": the map turns with where you look, or "North": north is always up), Range (meters of radius shown, 25 to 2000), FullMap (whether the player may open the full map) and Players ("Nearby": the players this client has, as dots, or "Off"). These are the place settings' values and ranges. An unknown key, a wrong type or a value out of range is an error that names it. Example: Minimap:SetLayout({Anchor = "BottomRight", Size = 160, Range = 300}) (client only) */
	setLayout(layout: { shape?: string | undefined; anchor?: string | undefined; offset?: (number)[] | undefined; size?: number | undefined; rim?: boolean | undefined; rotate?: string | undefined; range?: number | undefined; fullMap?: boolean | undefined; players?: string | undefined }): void;
}
const Minimap: MinimapService;

/** Spawn characters the server walks around the place and animates (server only). */
interface NPCsService {
	/** The NPC an Entity is (a World:Raycast hit, or NPC:GetEntity()), or nil when it is not a live NPC. (server only) */
	fromEntity(entity: Entity): NPC | undefined;
	/** Called on the spot before a hit lands on an NPC a script spawned (the handler may not wait), so the hit can be made bigger, smaller or blocked. info has Victim, Attacker (the Player or NPC who dealt it, nil for nobody), Amount (the damage the hit would do before Armor and Shield: a gun's already has its weak-spot multiplier and distance falloff in it, a blast's its falloff), DamageType (the hit's tag: "Bullet", "Melee", "Explosion", "Vehicle", ... or your own), Weapon (the Tool id of the weapon that dealt it) and Round (the round loaded on it), Position (where it landed), and the body part struck: Bone (the bone's name) and Region ("Head", "Body" or "Limb"). An NPC's only hitbox is its capsule, so Bone is nil and Region is "Head" for a shot or swing that landed on the top of it and "Body" for the rest; a blast, a car or a script's hit has no Region. Weapon and Round are nil for a hit no weapon dealt. Return a number to change the amount (up to 1,000,000), 0, a negative number or false to block the hit (nothing lands: no damage, no hit reaction, no knockdown or ragdoll, no blood or hit marker from a gun's shot, no kill, and Damaged does not fire), or nothing to leave it as it is. Guns, melee, explosions, projectiles, vehicles and TakeDamage from a script all pass here once; setting Health directly and falling out of the world do not. A melee hit asks before the victim's guard reacts, so a blocked swing does not break or stun a guard either; a hit you let through can still be blocked by the guard. Several handlers run in the order they connected, each seeing the amount the one before it left. A handler that errors leaves the damage unchanged (the error is logged), and damage you deal from inside a handler lands without running the handlers again. Friendly fire that is switched off and a dodge's first moments refuse a hit before it gets here. Keep it quick: it runs on every hit. Example: NPCs:OnDamaging(function(info) if info.Victim == boss and info.Region ~= "Head" then return 0 end end) makes only the boss's head hurt it. (server only) (server only) */
	onDamaging(handler: (info: { victim: NPC; attacker?: Player | NPC | undefined; amount: number; damageType: string; weapon?: string | undefined; round?: string | undefined; position: Vector3; bone?: string | undefined; region?: string | undefined }) => any): Connection;
	/** Spawn a character standing at position (its feet), facing yaw degrees (0 faces +X), and return it as an NPC. Every player sees it. look.Avatar (also spelled AvatarItemId) optionally selects an avatar body the place stores (its name in the place's avatar storage, a Custom avatar's included, or the item id); omit it to spawn an NPC with no rendered body. SkinTone and EyeColor are avatar palette ids ("tone_05"), Height is a percent from 95 to 105. Wearing dresses the NPC the way a crowd member is dressed: a list of {Slot, ItemId} entries naming clothing and hair items stored by the place (ItemId is the name in the place's avatar storage, or the item id) (Slot is hair, eyebrows, eyelashes, facial_hair, top, bottom, footwear, socks, legwear, outerwear, gloves or nails; one item per slot, at most 27). It needs AvatarItemId, and a body that cannot wear clothing shows none. An unknown slot, a repeated slot or a malformed item id fails the call; an item the place does not store is left off and logged. Every player sees the outfit, players who join later included. A place holds at most 100 NPCs at once; Destroy one to make room. (server only) */
	spawn(position: Vector3, look?: { avatar?: string | undefined; avatarItemId?: string | undefined; skinTone?: string | undefined; eyeColor?: string | undefined; height?: number | undefined; wearing?: ({ slot: string; itemId: string })[] | undefined } | undefined, yaw?: number | undefined): NPC;
}
const NPCs: NPCsService;

/** Send messages between the server and players. */
interface NetService {
	/** Get the remote with this name (the same name on server and client refers to the same remote). */
	remote(name: string): Remote;
}
const Net: NetService;

/** Smooth seeded noise for generating worlds (exact since 1.60): the same seed and position always give the same value, from -1 to 1, bit for bit on every machine (client and server). */
interface NoiseService {
	/** Layered noise (octaves, a whole number from 1 to 8, default 4: each twice as fine and half as strong) at (x, y) times frequency (default 1): natural terrain. Values are multiples of 1/65536, the same on every machine. A seed is a whole number from -2147483648 to 2147483647, and a coordinate times the frequency must stay within 8388608 either way; anything else is an error. */
	fbm2D(seed: number, x: number, y: number, octaves?: number | undefined, frequency?: number | undefined): number;
	/** Layered 3D noise, as Fbm2D. Values are multiples of 1/65536, the same on every machine. A seed is a whole number from -2147483648 to 2147483647, and a coordinate times the frequency must stay within 8388608 either way; anything else is an error. */
	fbm3D(seed: number, x: number, y: number, z: number, octaves?: number | undefined, frequency?: number | undefined): number;
	/** Gradient noise at (x, y) times frequency (default 1): about one hill per 1 / frequency units. Values are multiples of 1/65536, the same on every machine. A seed is a whole number from -2147483648 to 2147483647, and a coordinate times the frequency must stay within 8388608 either way; anything else is an error. */
	perlin2D(seed: number, x: number, y: number, frequency?: number | undefined): number;
	/** Gradient noise at (x, y, z) times frequency (default 1): caves, ore veins. Values are multiples of 1/65536, the same on every machine. A seed is a whole number from -2147483648 to 2147483647, and a coordinate times the frequency must stay within 8388608 either way; anything else is an error. */
	perlin3D(seed: number, x: number, y: number, z: number, frequency?: number | undefined): number;
}
const Noise: NoiseService;

/** Physics mode: a per-player mode a script switches on (server: Start, Stop, GetHeld, ForceDrop) in which the player has the gravity gun's controls with no tool: left mouse (right trigger) grabs a physics prop in reach and, held, throws it; right mouse (left trigger) drops it; the wheel moves it nearer or farther; R and the mouse (LB and the right stick) turn it. The mode's controls win over whatever is in hand, which stays in hand and does nothing until Stop. Nothing is on unless a script calls Start. The client calls (PickUp, Throw, Drop, Adjust) drive it for Keys = "script". Player.Lifted, Dropped and GrabRefused report what happens, each with a via of "physics_mode". */
interface PhysicsModeService {
	/** Moves and turns the held prop, the job of the wheel and the turn keys; for Keys = "script". distanceSteps is whole 25 cm notches (positive moves the prop farther, negative nearer; fractions round), and yaw, pitch and roll are degrees, turned around the view's axes (the Start Rotate and RotateSnap rules apply, and Rotate = false ignores them). Does nothing when nothing is held. The server clamps every value to the hold's limits and takes a limited number of calls a second. (client only) */
	adjust(distanceSteps: number, yaw: number, pitch: number, roll: number): void;
	/** Lets go of what the player holds (Dropped, how "dropped"); for Keys = "script". Does nothing when physics mode is off or nothing is held. (client only) */
	drop(): void;
	/** Makes the player let go of what they hold, any of the three ways (physics mode, the gravity gun or telekinesis); Dropped fires with how "forced". Returns whether they held anything. The mode itself stays on. 1.121: it drops what they hold by hand (Entity.Holdable) too. (server only) */
	forceDrop(player: Player): boolean;
	/** The physics prop the player holds, any of the three ways (physics mode, the gravity gun or a staff's telekinesis), or nil when they hold nothing (or the prop has no Entity). 1.121: a prop held by hand (Entity.Holdable) counts too. (server only) */
	getHeld(player: Player): Entity | undefined;
	/** Grabs the prop the aim is on, as the left mouse button does with nothing held; for Keys = "script". Sends the request to the server, which checks it (reach, mass, anchored, Entity.Grabbable, another holder) and answers with Player.Lifted or Player.GrabRefused. Returns "sent", or "not_active" when physics mode is off for this player. (client only) */
	pickUp(): string;
	/** Turns physics mode on for one player (a second Start replaces the first; a prop they hold stays held if the new settings still allow it). Every option is optional. MaxMass (kg, 50; 1 to 5,000) is the heaviest prop they may grab. Reach (cm from the eyes, 300; 100 to 2,000) is how far a grab reaches. MinHold (cm, 75; at least 25, at most MaxHold) and MaxHold (cm, 300; MinHold to 2,000) are the closest and farthest hold; Hold (cm, 150) is where a grab starts, and a Hold outside them is read as the nearest end. A script that gives only a MinHold above 300 must give a MaxHold with it, and one that gives only a MaxHold below 75 a MinHold, or Start fails. ThrowSpeed (cm/s, 1,500; 0 to 10,000) is the throw's strength, 0 for no throw. ThrowDamage (0; up to 1,000) is the point damage a thrown prop does to what it hits: a held prop never hurts. Rotate (true) lets the turn keys turn the prop; RotateSnap (degrees, 0 for free; up to 180) turns it in whole steps. Cooldown (seconds, 0.25; up to 60) is the wait after a let-go. Keys is "default" (the controls above) or "script" (no keys at all, and the weapon in hand keeps working: the place's client scripts drive the mode with PickUp, Throw, Drop and Adjust). Cursor (false) aims with the mouse cursor instead of the crosshair (a gamepad keeps the crosshair). The mode refuses players, NPCs, vehicles, anchored props and props with Entity.Grabbable false, and drops a prop when the holder stands on it or is hit. Fails for a value out of range or the wrong type. (server only) */
	start(player: Player, options?: { maxMass?: number | undefined; reach?: number | undefined; minHold?: number | undefined; hold?: number | undefined; maxHold?: number | undefined; throwSpeed?: number | undefined; throwDamage?: number | undefined; rotate?: boolean | undefined; rotateSnap?: number | undefined; cooldown?: number | undefined; keys?: string | undefined; cursor?: boolean | undefined } | undefined): void;
	/** Turns physics mode off for one player. A prop they hold drops (Dropped, how "stopped"). The weapon in hand works again at once. (server only) */
	stop(player: Player): void;
	/** Throws what the player holds along the crosshair at the Start ThrowSpeed; for Keys = "script". Returns "sent", or "not_active" when physics mode is off for this player. The server decides: with nothing held, or a ThrowSpeed of 0, nothing happens. (client only) */
	throw(): string;
}
const PhysicsMode: PhysicsModeService;

/** Placing mode: a ghost that follows a player's camera, snapping, a server check and cancellable events, switched on by a script (server: Start, Stop; client: the controls). Nothing is on unless a script calls Start. Costs, owners, build zones and health are the place's own scripts. */
interface PlacingService {
	/** Puts the carried piece back: it never moved, and the server raises OnMoveCanceled with Reason "cancel". Does nothing when no piece is carried (the default leave key does this while carrying, and leaves placing mode otherwise). (client only) */
	cancel(): void;
	/** Places the ghost's piece: sends the request to the server, which checks it again. Returns "sent", or the reason the ghost is red ("out_of_reach", "overlaps", "cap", a hint from SetItemHint) and nothing is sent. While the player carries a piece (Move), it sends the move of that piece instead of a new one. (client only) */
	confirm(): string;
	/** The ghost now, or nil while placing mode is off for this player. Valid says whether Confirm would send; Reason says why not. Moving is the placed piece the player is carrying (the ghost stands in for it), nil when they are placing a new piece. (client only) */
	getGhost(): { item: string; position: Vector3; rotation: Vector3; valid: boolean; reason: string; moving?: Entity | undefined } | undefined;
	/** Hands a piece to a player in placing mode to carry: the ghost then takes its place on their screen, facing the way it faced. Use it for a menu, a Pointer click or anything else that picks the piece (the crosshair key does not need it). The same entity moves, so it keeps its id, attributes, tags and PlacedBy (the original placer). Only a piece that placing mode made can be moved, and the player must have called Start. A player who carries another piece puts it back first (OnMoveCanceled, "cancel"). Returns "applied" (also when they already carry that piece) or why not: "not_placing" (no Start for them), "no_player", "not_a_piece" (a map entity, a physics body, a piece that is gone, or from 1.113 a piece of another dimension than the player's), "out_of_reach" (farther than the Start Reach from their eyes), "in_use" (another player carries it), "canceled" or the text OnPieceMoving gave when it refused the pick up. (server only) */
	move(player: Player, piece: Entity): string;
	/** The ghost's item, place, rotation, validity or reason changed (at most once a frame). Draw your own hotbar or cost tooltip from it. (client only) */
	onGhostChanged(handler: (ghost: { item: string; position: Vector3; rotation: Vector3; valid: boolean; reason: string; moving?: Entity | undefined }) => void): Connection;
	/** A player left placing mode with the default keys (right mouse or Escape). Their mode is off now; call Start again to bring it back. (server only) */
	onLeft(handler: (info: { player: Player }) => void): Connection;
	/** A carried piece was not moved after all; it stays where it was. Reason is "cancel" (the player put it back, or picked up another piece), "stop" (Stop, or a new Start, ended their mode), "gone" (the piece was destroyed) or "left" (the player left the server; Player is then nil, so UserId says who). Piece no longer exists after "gone". A refused pick up does not raise it, because nothing was carried. (server only) */
	onMoveCanceled(handler: (info: { player?: Player | undefined; userId: string; piece: Entity; item: string; reason: string }) => void): Connection;
	/** A piece was put down at its new place. It is the same Entity, so its Position and Rotation are the new ones, and its id, attributes, tags and PlacedBy are unchanged (PlacedBy stays the original placer, not the mover). From is where it was. Save the new layout here; the engine's own save reads the piece's pose, so the piece comes back at its new place under the same item. (server only) */
	onPieceMoved(handler: (info: { player: Player; piece: Entity; item: string; from: { position: Vector3; rotation: Vector3 } }) => void): Connection;
	/** Called when a player picks a placed piece up and again when they put it down, on the spot (the handler may not wait). Return false to refuse, and as a second value the reason the player sees (Luau: return false, "Not your piece"; any language: return the reason text on its own). Stage is "Pick" (they want to carry it: Position and Rotation are where the piece is now, the same as From; a refusal here means they never pick it up, and it is how a script decides who may move what: compare Piece.PlacedBy with Player.UserId, or look at your own tables) or "Drop" (they want to put it down: Position and Rotation are where it would go, and Socket names the socket it joins, if any; a refusal shows on their ghost and they keep carrying it, to try another spot). From is where the piece was when picked up. Piece is the same Entity throughout. Raised for the crosshair key and for Placing:Move alike, after the engine's own checks (reach, overlap, snap). A move adds no piece, so MaxPieces does not apply to it. (server only) */
	onPieceMoving(handler: (info: { player: Player; piece: Entity; item: string; stage: string; position: Vector3; rotation: Vector3; socket?: string | undefined; from: { position: Vector3; rotation: Vector3 } }) => any): Connection;
	/** A piece went in. Piece is an ordinary Entity: give it attributes, tags and health, move it or Destroy it. Piece.PlacedBy is the placer's UserId. (server only) */
	onPiecePlaced(handler: (info: { player: Player; item: string; piece: Entity }) => void): Connection;
	/** Called before a player's piece goes in, on the spot (the handler may not wait). Return false to refuse it, and as a second value the reason the player sees (Luau: return false, "Not enough wood"; any language: return the reason text on its own). The player's ghost shows it. Raised for placing by keys and for PlaceAsPlayer, after the engine's own checks. (server only) */
	onPiecePlacing(handler: (info: { player: Player; item: string; position: Vector3; rotation: Vector3; socket?: string | undefined }) => any): Connection;
	/** The pieces saved by an earlier run of this place are back (the place file's settings.placing.persistence is "server"). Raised once, before players join, with how many. Their attributes came back too, so rebuild your own tables here. (server only) */
	onPiecesLoaded(handler: (info: { count: number }) => void): Connection;
	/** Picks up the placed piece under the aim, for Keys = "script" with Move = true in Start (the default keys do it with F, or the left trigger on a gamepad). Sends the request to the server, which finds the piece itself and checks it (reach, whether another player carries it, OnPieceMoving with Stage "Pick"). Returns "sent", or why nothing was sent: "not_placing" (placing mode is off for this player), "move_off" (Start did not set Move = true) or "carrying" (a piece is already carried: put it down or back first). The server's answer arrives as the ghost: while it carries the piece GetGhost has Moving set; a refusal shows as the ghost's Reason. (client only) */
	pickUp(): string;
	/** Places a piece for a player, as if they did it with placing mode: the rate limit (5 a second), reach from their eyes, overlap, the caps and OnPiecePlacing all apply. The player does not need Start, but item must be a place StaticMesh asset id or an entity id of the place. position is where the piece's origin goes and rotation its pitch, yaw and roll in degrees; no snapping. Returns "applied" or why not: "no_player", "unknown_item", "rate", "out_of_reach", "overlaps", "other_dimension" (1.113: in the way of a piece of another dimension, which still blocks), "cap", "canceled", "failed" (the piece could not be made), a "still downloading" message while the item's mesh loads, or the text OnPiecePlacing gave. The piece is in the player's dimension (Player.Dimension; 1.113). (server only) */
	placeAsPlayer(player: Player, item: string, position: Vector3, rotation?: Vector3 | undefined): string;
	/** Turns the ghost by steps of RotationStep (negative turns the other way). (client only) */
	rotate(steps: number): void;
	/** Picks the ghost's item: its place in the Start list, from 1. For Keys = "script" (the wheel does it with the default keys). (client only) */
	selectItem(index: number): void;
	/** Tells a player's ghost that item is not allowed right now, and why ("Need 10 wood"): it shows red with this text before they click, which the player's own machine cannot know. nil clears it. At most 120 characters. The server's check still decides. (server only) */
	setItemHint(player: Player, item: string, hint?: string | undefined): void;
	/** Turns socket snapping on or off for the ghost (G does it with the default keys). (client only) */
	setSnap(enabled: boolean): void;
	/** Gives an item its sockets, replacing the ones its mesh has in the place file (an empty list removes them). A socket is a named point on a piece: Position in cm and Rotation in degrees in the mesh's own space (a template's scale stretches it with the mesh, so a cube's edge is at 50), its facing the forward (+X) axis, a Kind ("wall_bottom") and the kinds it Accepts. A piece snaps where a socket meets one of another piece whose kind it accepts, or whose Accepts lists its kind. Up to 32 sockets, names and kinds of letters, digits and _. Use it for a template entity or a piece made at runtime, which have no mesh sockets. (server only) */
	setSockets(item: string, sockets: ({ name: string; kind: string; position: Vector3; rotation?: Vector3 | undefined; accepts?: (string)[] | undefined })[]): void;
	/** Turns placing mode on for one player (a second Start replaces the first). Items lists what they can place, 1 to 64 entries: ids of the place's StaticMesh assets or of entities of the place used as templates (cloned as they are, so keep one out of players' sight; a physics entity or an NPC is refused). Grid (cm, none by default) snaps a piece's position, RotationStep (degrees, 90) is one rotate press, Snap (true) joins pieces at their sockets, Reach (cm from the eyes, 800, at most 2,000) is how far they can place, MaxPieces (200, at most 2,000) is the most pieces this player may have in the place, SnapRadius (cm, 60; 1 to 500) is how close a socket must be held to another to join it. Names (optional) maps an item to the name the hint line shows for it; without one the line shows the id made readable (ent_tpl_floor is Floor). Keys is "default" (left mouse places, the wheel picks the item, R and Shift+R rotate, G toggles snap, right mouse leaves; on a gamepad the right trigger places, D-pad left and right pick the item, RB and LB rotate, D-pad up toggles snap, B leaves) or "script" (no keys: the place's client scripts drive the mode with SelectItem, Rotate, SetSnap, Confirm, PickUp and Cancel).The ghost follows the camera on the player's machine; nothing goes to the server until they place. OnPiecePlacing can refuse. Move (false by default) lets the player pick up a piece that placing mode already placed and move it: with the default keys the pick up key (F, or the left trigger on a gamepad) while aiming at it, or, with any Keys, the Move method on the server or PickUp on the client. The same ghost then carries it (rotate, snap), the place key puts it down (it moves) and the leave key or Cancel puts it back. With Move = true, Items may be left out or empty: a move-only mode that places nothing new. Nothing about moving is on unless Move is true or a script calls Placing:Move. (server only) */
	start(player: Player, options: { items?: (string)[] | undefined; grid?: number | undefined; rotationStep?: number | undefined; snap?: boolean | undefined; reach?: number | undefined; maxPieces?: number | undefined; keys?: string | undefined; snapRadius?: number | undefined; names?: Record<string, string> | undefined; move?: boolean | undefined }): void;
	/** Turns placing mode off for one player and removes their ghost. Pieces they placed stay. (server only) */
	stop(player: Player): void;
}
const Placing: PlacingService;

/** Everyone in the session. */
interface PlayersService {
	/** Whether a player gets their first character by themselves when they join (true by default). Set it false at the top of a server script to hold every first spawn back: players join with no character (Player.Character is nil, the camera waits at the place's spawn point, menus and UI work) until a script calls Player:Spawn on them, for a character select, a lobby or an intro. Players who join before the scripts start wait for them, so setting it at the top is in time for everyone. Deaths are Respawn.AutoRespawn's. Setting it later applies to players who have not had a character yet. (server only) */
	autoSpawn: boolean;
	/** The player on this machine. Always set in client scripts (they start once it exists); nil on a dedicated server. */
	readonly localPlayer: Player;
	/** A player joined after the handler connected. Does not replay existing players; use Players:OnPlayer to handle players already present and future joins. */
	readonly playerAdded: Signal<[player: Player]>;
	/** A player is leaving. */
	readonly playerRemoving: Signal<[player: Player]>;
	/** The player whose character this entity is right now, or nil. */
	getPlayerFromCharacter(character: Entity): Player | undefined;
	/** Players currently in the session. */
	getPlayers(): (Player)[];
	/** Call handler for every player's character: those that exist now and every fresh one after (joining, respawning, Player:Respawn, Player:Spawn). The place to give weapons, set attributes or move a player when their character is ready. Not called for a character that is dead and waiting to respawn. Example: Players:OnCharacter(function(player, character) Backpack:Grant(player, "Sword") end) (server only) */
	onCharacter(handler: (player: Player, character: Entity) => void): Connection;
	/** Called on the spot before a hit lands on a player (the handler may not wait), so the hit can be made bigger, smaller or blocked. info has Victim, Attacker (the Player or NPC who dealt it, nil for nobody), Amount (the damage the hit would do before Armor and Shield: a gun's already has its weak-spot multiplier and distance falloff in it, a blast's its falloff), DamageType (the hit's tag: "Bullet", "Melee", "Explosion", "Vehicle", ... or your own), Weapon (the Tool id of the weapon that dealt it) and Round (the round loaded on it), Position (where it landed), and the body part struck: Bone (the bone's name) and Region ("Head", "Body" or "Limb"). A shot names the bone it struck, a melee swing the bone nearest where it landed; a bone the body does not know is "Body"; a blast, a car or a script's hit names none (Bone and Region nil). Weapon and Round are nil for a hit no weapon dealt. Return a number to change the amount (up to 1,000,000), 0, a negative number or false to block the hit (nothing lands: no damage, no hit reaction, no knockdown or ragdoll, no blood or hit marker from a gun's shot, no kill, and Damaged does not fire), or nothing to leave it as it is. Guns, melee, explosions, projectiles, vehicles and TakeDamage from a script all pass here once; setting Health directly and falling out of the world do not. A melee hit asks before the victim's guard reacts, so a blocked swing does not break or stun a guard either; a hit you let through can still be blocked by the guard. Several handlers run in the order they connected, each seeing the amount the one before it left. A handler that errors leaves the damage unchanged (the error is logged), and damage you deal from inside a handler lands without running the handlers again. Friendly fire that is switched off and a dodge's first moments refuse a hit before it gets here. Keep it quick: it runs on every hit. Example: Players:OnDamaging(function(info) if info.Region == "Head" and info.DamageType == "Melee" then return info.Amount * 2 end end) doubles melee headshots (a gun's Amount already carries its own headshot multiplier, so doubling it there stacks on that). (server only) (server only) */
	onDamaging(handler: (info: { victim: Player; attacker?: Player | NPC | undefined; amount: number; damageType: string; weapon?: string | undefined; round?: string | undefined; position: Vector3; bone?: string | undefined; region?: string | undefined }) => any): Connection;
	/** Call handler for every player: those already here and everyone who joins later. The usual way to set players up. */
	onPlayer(handler: (player: Player) => void): Connection;
}
const Players: PlayersService;

/** Point at, click and drag 3D objects with the mouse or a gamepad (client only, apart from CanReach). Start turns picking on for the local player for the objects you list; nothing happens until a script calls it. The plain cursor-ray reads (GetScreenPosition, GetRay, Hit) change nothing and work without Start. Screen positions run from 0, 0 (top-left of the game view) to 1, 1 (bottom-right). Clients say what they want and the server decides: send Clicked and DragEnded over a Remote, check them on the server with CanReach and your own rules, then move the real object. */
interface PointerService {
	/** A press and release on the same listed target with no drag (client only). This is the one most scripts want; send it to the server over a Remote and let the server decide. (client only) */
	readonly clicked: Signal<[entity: Entity, player: Player | undefined, button: string]>;
	/** The drag ended (client only). Position and Rotation are where the ghost was. Valid is false when SetDragHint had the ghost red, with Reason its text. DroppedOn is the listed object under the cursor at release (drop a gem on a slot). Canceled is true for Cancel, or for a release where "Surface" found nothing. Send the move to the server over a Remote when it is not canceled; the real object has not moved until the server moves it. (client only) */
	readonly dragEnded: Signal<[entity: Entity, drop: { position: Vector3; rotation: Vector3; valid: boolean; reason?: string | undefined; droppedOn?: Entity | undefined; canceled: boolean }]>;
	/** A listed object started being dragged (client only; Drag must be true). (client only) */
	readonly dragStarted: Signal<[entity: Entity, player: Player | undefined]>;
	/** The ghost moved while dragging (client only), at most once a frame. Do not fire a Remote on every one. (client only) */
	readonly dragged: Signal<[entity: Entity, position: Vector3, rotation: Vector3]>;
	/** The hovered or snapped target changed (client only). nil means nothing. Fires whether or not Mantle draws the outline, so a script that turned the outline off (Outline = false) can draw its own. (client only) */
	readonly hoverChanged: Signal<[entity: Entity | undefined, player: Player | undefined]>;
	/** A pointer button went down (client only). button is "Select" or "Alt"; the target is whatever is under the cursor at that moment. (client only) */
	readonly pressed: Signal<[entity: Entity | undefined, player: Player | undefined, button: string]>;
	/** A pointer button came up (client only). button is "Select" or "Alt". (client only) */
	readonly released: Signal<[entity: Entity | undefined, player: Player | undefined, button: string]>;
	/** Whether the player can reach the target: one distance check and one trace. MaxDistance (cm, 800 by default, at most 100,000) is measured from From (the player's eyes by default) to the target's bounds center, or the point itself. LineOfSight (true by default) also needs a clear line from there, ignoring the player's character and the target. The server never knows a client's fixed camera, so a script that showed one passes the camera spot it told the client as From. false when the player has no character and no From is given. Counts toward the 256 spatial queries a frame per script. Use it to check a Clicked or DragEnded request before acting on it. (server only) */
	canReach(player: Player, target: Entity | Player | Vector3, options?: { maxDistance?: number | undefined; lineOfSight?: boolean | undefined; from?: Vector3 | undefined }): boolean;
	/** What is under the cursor (or snapped to) now: Entity, and Player when it is a player's character; both nil when nothing is. Only listed objects count. (client only) */
	getHovered(): { entity?: Entity | undefined; player?: Player | undefined };
	/** Camera:ScreenToRay at the cursor's spot (see GetScreenPosition); nil when there is no spot. Works under every camera, including a fixed or top-down one. (client only) */
	getRay(): { origin: Vector3; direction: Vector3 } | undefined;
	/** The cursor's spot on screen, 0 to 1 each way. It reads the mouse while the mouse cursor shows, or the pad cursor in "cursor" mode; in "snap" mode it is the snapped target's screen point. nil when no cursor shows and nothing is snapped. (client only) */
	getScreenPosition(): { x: number; y: number } | undefined;
	/** Where the cursor hits anything: World:Raycast along GetRay, with the same params (MaxDistance, by default and at most 1 km; Include, Exclude, Tag, IgnorePlayers) and the same result table. Counts toward the 256 spatial queries a frame per script. nil when there is no cursor or nothing is hit. Like World:Raycast, it hits the place's scenery only within about 256 m of the player. Use it for map pins and click-to-move; picking listed objects is Start's job. (client only) */
	hit(params?: { maxDistance?: number | undefined; include?: (Entity | Player)[] | undefined; exclude?: (Entity | Player)[] | undefined; tag?: string | undefined; ignorePlayers?: boolean | undefined }): { entity: Entity; player?: Player | undefined; position: Vector3; normal: Vector3; distance: number } | undefined;
	/** Makes the ghost red with this reason ("Slot full", at most 120 characters). nil makes it valid again. A red drop still fires DragEnded, with Valid false and the text as Reason, so your script decides what that means; the server's check still decides. (client only) */
	setDragHint(text?: string | undefined): void;
	/** Turns the ghost while dragging: pitch, yaw and roll in degrees added to the object's own. Ignored when nothing is being dragged. The place's own keys call this through Input:BindAction. (client only) */
	setDragRotation(rotation: Vector3): void;
	/** Turns picking on for the local player. A second Start, from any client script of the place, replaces the first; picking ends with Stop, or when the script that started it stops, and stays on through respawns. Options: Tag and/or Include (what can be picked: at least one is required; Include holds at most 256 Entities or Players, a player standing for their character; with both, only entries carrying the tag), DropOnlyTag and/or DropOnly (the same two, for objects that are listed but never dragged, such as an inventory slot: they hover, click and show up as DroppedOn, and pressing and moving on one does nothing and shows no ghost; they can stand in place of Tag and Include; an object in both lists can be dragged), Gamepad ("snap", the default, jumps between pickable objects; "cursor" moves a cursor with a stick), CursorStick ("Left" or "Right": the stick that moves the pad cursor, or flicks between targets in snap mode; the D-pad always works; "Left" by default), HoldMovement (true by default: stops moving, looking and attacking while picking, as a modal UI does; the place's own Input keys are still heard, so a key can turn picking off; the menu key still works; chat and the leaderboard key are off until picking stops), MaxDistance (cm from the camera, 5,000 by default, at most 100,000), Outline ("#RRGGBB" for the hover outline on this player's screen, "#FFD140" by default, or false to draw none and use HoverChanged to draw your own), Drag (true lets listed objects be dragged; default false) and DragPlane ("Surface", the default: the ghost goes where the cursor hits anything but the ghost, the dragged object and characters; or "Horizontal": the flat plane through the point where the object was grabbed), Ghost (true by default; false draws no drag ghost and leaves the dragged object in place on this screen, so your own visuals, drawn from Dragged, replace it) and Cursor (true by default; false shows no mouse cursor icon, so you can draw your own at GetScreenPosition; picking works the same). Everything Mantle draws can be turned off this way, and HoverChanged, Dragged and GetScreenPosition give a script the same information. Start shows the mouse cursor as UI:SetCursorVisible(true) does and Stop puts back what was there. Script UI under the cursor comes first: nothing in the world is hovered and Select goes to the UI. The Pointer controls are listed in the Controls tab. Example: Pointer:Start({Tag = "MatItem", Drag = true, Outline = "#FFD140"}) (client only) */
	start(options: { tag?: string | undefined; include?: (Entity | Player)[] | undefined; dropOnlyTag?: string | undefined; dropOnly?: (Entity | Player)[] | undefined; gamepad?: string | undefined; cursorStick?: string | undefined; holdMovement?: boolean | undefined; maxDistance?: number | undefined; outline?: string | boolean | undefined; drag?: boolean | undefined; dragPlane?: string | undefined; ghost?: boolean | undefined; cursor?: boolean | undefined }): void;
	/** Turns picking off and puts back the cursor, the camera control and the movement exactly as they were before Start. Does nothing when picking is off. (client only) */
	stop(): void;
}
const Pointer: PointerService;

/** Fire projectiles from a server script: a ball, rocket, arrow, cube or one of the place's own meshes that flies under gravity, hits what is in its way, hurts it, and can explode. Each flies on the server and shows on every player's screen. Fire returns an id; Hit and Expired say how it ended. A projectile never hits the player or NPC that fired it, and a hit goes through the same damage path weapons use (armor, shield, friendly fire, Damaged and Died). Weapon damage, fire rate and ammo stay the game's: this is for your own gadgets, traps and turrets. At most 64 projectiles fly at once. */
interface ProjectilesService {
	/** A projectile's lifetime ran out without hitting anything, on the server. position is where it was (it has exploded there if it had ExplodeOnExpire). Cancel never fires this. (server only) */
	readonly expired: Signal<[id: number, tag: string | undefined, position: Vector3]>;
	/** A projectile hit something, on the server. id is what Fire returned and tag the Tag it was given (nil without one). entity is the thing it struck (an NPC's entity too; NPCs:FromEntity gives the NPC), player is set when that was a player's character, and both are nil when it hit plain ground or a wall. position is where. The damage and any explosion have already happened; the projectile is gone. (server only) */
	readonly hit: Signal<[id: number, tag: string | undefined, entity: Entity | undefined, player: Player | undefined, position: Vector3]>;
	/** Take a projectile out of the air: it vanishes without Hit or Expired, and without exploding. Returns false when it has already ended. (server only) */
	cancel(id: number): boolean;
	/** Launch a projectile and return its id. options: Position (where it starts) and either Velocity (a Vector3 in centimeters per second: the direction and speed) or Target (a point to hit; it is aimed at that point at Speed, 3000 by default, arcing for gravity; a target out of reach gets the flattest shot it can); GravityScale (1 by default; 0 flies dead straight, up to 10), Lifetime (seconds before it expires, 5 by default; 0.1 to 30), Look ("Ball" the default, "Rocket", "Arrow", "Cube", "Invisible", or the id of one of the place's StaticMesh assets, as Assets:Spawn takes: that mesh flies with the materials the place gave it, everyone sees it, and an uploaded mesh still downloading on a player's machine shows once it is there; only the look changes, it still hits like a ball 10 cm in radius times Scale), Color ("#RRGGBB", for the built-in looks; with a mesh Look it is an error), Scale (0.1 to 10; a mesh is drawn at its own size times Scale), Rotation (a Vector3 of pitch, yaw and roll in degrees, -360 to 360 each: turns the look against the way it flies, so a mesh modelled along another axis points forward), Spin (a Vector3 of degrees a second about the same axes, up to 7200 each: Vector3.new(0, 0, 720) rolls it twice a second about the way it flies, Vector3.new(-720, 0, 0) tumbles it end over end; only the look turns, about the mesh's pivot), Damage (to what it hits directly: 25 by default, or 0 when it has an Explosion; 0 to 1000000), DamageType ("Bullet" by default), Explosion (a table like Explosions:Create's options: it goes off where the projectile hits, and replaces the direct damage unless you also give Damage), ExplodeOnExpire (true: it goes off where it is when the lifetime ends, like a grenade; it needs an Explosion table, otherwise it explodes with the defaults), Tag (a name up to 64 characters Hit and Expired give back, so a handler knows which of its projectiles ended) and Attacker (the Player who gets the credit, whose team friendly fire protects, and who it never hits). Dimension (1.113, a whole number, see Player.Dimension): the dimension it flies, hits and explodes in (the Attacker's without it, 0 with no Attacker). Example: Projectiles:Fire({Position = muzzle, Velocity = aim * 2500, Look = "Rocket", Attacker = player, Explosion = {Radius = 400, Damage = 90}}), or a thrown bottle: Projectiles:Fire({Position = hand, Velocity = aim * 1500, Look = "ast_bottle", Spin = Vector3.new(-540, 0, 0), Attacker = player}) (server only) */
	fire(options: { position: Vector3; velocity?: Vector3 | undefined; target?: Vector3 | undefined; speed?: number | undefined; gravityScale?: number | undefined; lifetime?: number | undefined; look?: string | undefined; color?: string | undefined; scale?: number | undefined; rotation?: Vector3 | undefined; spin?: Vector3 | undefined; damage?: number | undefined; damageType?: string | undefined; explosion?: { radius?: number | undefined; damage?: number | undefined; innerRadius?: number | undefined; falloff?: number | undefined; damageType?: string | undefined; impulse?: number | undefined; ragdoll?: boolean | undefined; ragdollSeconds?: number | undefined; lineOfSight?: boolean | undefined; effect?: string | undefined; sound?: boolean | undefined } | undefined; explodeOnExpire?: boolean | undefined; tag?: string | undefined; attacker?: Player | undefined; dimension?: number | undefined }): number;
}
const Projectiles: ProjectilesService;

/** Seeded random numbers (#169): the same seed and index always give the same value, on every machine (client and server), whatever was asked before. Draw i of a seed never depends on draw i - 1: ask for any index in any order. A seed is a whole number from -2147483648 to 2147483647 and an index a whole number from 0 to 4294967295; anything else is an error. */
interface RandomService {
	/** A whole number from `min` to `max`, both included: draw `index` of the stream `seed`. min and max are whole numbers, min at most max, at most 4294967295 apart. */
	int(seed: number, index: number, min: number, max: number): number;
	/** A number from 0 up to, never reaching, 1: draw `index` of the stream `seed`. */
	number(seed: number, index: number): number;
}
const Random: RandomService;

/** How a death becomes a respawn. By default a dead player respawns on their own after a short wait at a spawn point the place picks. Change the wait, or turn automatic respawning off to run rounds where the dead stay down until you bring them back with Player:Respawn. The server decides; there is nothing for a client script here. Player.Respawned fires when a player gets a fresh character. */
interface RespawnService {
	/** Whether a dead player respawns by themselves after Delay (true by default). Set it false and the dead stay dead until a script calls Player:Respawn on them. Applies to deaths from then on. (server only) */
	autoRespawn: boolean;
	/** Seconds a dead player's body stays before it is removed (10 unless a script changes it). Setting it clamps to 0..600 (0 removes the body at once) and applies to deaths from then on, not to a body already lying there. The body stays after its player respawns by themselves, but Player:Respawn on a player who is still dead removes it at once. With AutoRespawn false it is not used: the body stays until a script respawns the player. Every body costs the server and the players about as much as a standing character, so use long times where deaths are rare. (server only) */
	bodyTime: number;
	/** Seconds a dead player waits before the game respawns them (5 unless the place or a script changes it). Setting it clamps to 0..600 and applies to deaths from then on, not to a respawn already counting down. (server only) */
	delay: number;
	/** Choose where players spawn: picker(player) is asked for every spawn, the first one when they join and every one after (a death, Player:Respawn or Player:Spawn without a position), and the character appears straight there. Return a Vector3, or {Position = Vector3, Yaw = number?} to face a way too (degrees; the place's spawn point's way when left out), or nil to let the place's own spawn points pick (settings.respawnMode); a spot outside the world (below the kill floor or past its edge) is refused with a warning and the place's spawn points pick too. It runs inside the spawn, so it must answer at once: no waiting, and no Spawn or Respawn from inside it. Calling it again replaces the picker; nil removes it. Example: Respawn:SetSpawnPicker(function(player) return teamBases[player.Team] end) (server only) */
	setSpawnPicker(picker?: (player: Player) => any | undefined): void;
}
const Respawn: RespawnService;

/** Facts about the running script. */
interface ScriptService {
	/** True when this script runs on a client. */
	readonly isClient: boolean;
	/** True when this script runs on the server. */
	readonly isServer: boolean;
	/** Display name: the script file's name without extension. */
	readonly name: string;
	/** The name this place's storage gives the script package this script belongs to, or "" for one of the place's own scripts. Example: Script.Package is "KillBricks" for Packages/KillBricks/Server/Main.luau. */
	readonly package: string;
	/** Path relative to the Scripts folder, e.g. "Server/Rounds.luau". */
	readonly path: string;
	/** The Script Points placed for this script's package: each an entity at the point's position, tagged with the package's storage name, its parameters readable with GetAttribute (numbers and true/false already converted, as the package declares them). Points that are switched off are left out. Empty for one of the place's own scripts. A package's scripts run once, not once per point: loop over Script.Points. Example: for _, point in Script.Points do print(point:GetAttribute("speed")) end */
	readonly points: (Entity)[];
	/** The settings this place gives this script's package, set once for the whole package in Place Settings > Storage: setting name to value, already converted as the package declares them (a number, true/false, or text; a choice is its text). A setting the place leaves unset has the package's default; one with no default and no value is missing (nil). Empty for one of the place's own scripts. A fresh table on every read. Example: local roundLength = Script.Settings.RoundLength */
	readonly settings: Record<string, boolean | number | string>;
	/** "server" or "client". */
	readonly side: string;
}
const Script: ScriptService;

/** Read the API keys and webhook URLs you set for this place, so they never sit in your scripts. Server scripts on a hosted server only. */
interface SecretsService {
	/** The value you set for the secret called name (in the editor plugin's place settings), or nil when this place has none by that name or secrets are not available here (see Secrets:IsAvailable). Names are upper-case letters, digits and underscores, starting with a letter: DISCORD_WEBHOOK. The server loads them once, before any script starts, so a value is there from your script's first line (if the server can't reach Mantle for 20 seconds, the scripts start without them and they arrive later); one you change in the plugin reaches servers that start after the change. Never send a value to a player (in a remote event, state, an attribute, chat or UI): anything a client gets, its player can read. Use it to call a service from the server, and keep keys you can rotate. When you test locally with -MantlePlace, values come from secrets.local.json beside the place file: {"DISCORD_WEBHOOK": "https://..."}. Keep that file out of version control. Example: local hook = Secrets:Get("DISCORD_WEBHOOK") if not hook then print("set DISCORD_WEBHOOK for this place") end (server only) */
	get(name: string): string | undefined;
	/** Whether this server loaded the place's secrets, so Secrets:Get answers from them. False in standalone or listen play of a published place, on a community server, while the server has not reached Mantle yet, and in a place whose scriptApi is older than 1.47 (the editor records it from your scripts); Secrets:Get then reads nil for every name. True with no secrets set. Example: if not Secrets:IsAvailable() then print("no secrets here: posting to Discord is off") end (server only) */
	isAvailable(): boolean;
}
const Secrets: SecretsService;

/** Facts about the server this session runs on (server only). */
interface ServerService {
	/** The id of the private server this session belongs to, or nil for a public session. (server only) */
	readonly privateServerId: string | undefined;
	/** The Mantle account id (a plain UUID) of the private server's owner, or nil for a public session. (server only) */
	readonly privateServerOwnerId: string | undefined;
	/** The server is shutting down: an operator's stop, the restart of an empty server, or a restart for an update (server only). Fires once, then Players.PlayerRemoving fires for every player still in, so save-on-leave code runs for them too. Save place-wide data here. After that the scripts keep running for up to 8 seconds (2 in single player): handlers that wait (task.wait, task.delay, an Http or ordered DataStore request) resume, players' attributes stay readable, and the server waits for every DataStore write (Set, SetForPlayer, Remove) until 10 seconds after Closing (3 in single player); a write still unsent then is lost and logged. It ends sooner once no script has a timed wait due in that time and no request is on its way. Nothing new starts meanwhile: no player joins, no PlayerAdded, and nothing can be spawned (the world is closing; clients see no further changes). Example: Server.Closing:Connect(function() DataStore:Set("round", round) end) (server only) */
	readonly closing: Signal<[]>;
}
const Server: ServerService;

/** Play the sounds uploaded with this place: effects and loops, flat or placed in the world, and one music track per player. */
interface SoundsService {
	/** Play one of the sounds uploaded with this place (a sound emitter's Entity.SoundId, or its id in the place's assets). From a client script only this player hears it; from a server script every player does, or only params.Player. Give Position or AttachTo to place it in the world, where it fades to silence at Radius cm (4000 by default); without either it plays flat, like interface sounds. Volume 0 to 2 (1), Pitch 0.5 to 2 (1), Looped (false), FadeIn seconds (0). A sound that has not finished downloading starts when it arrives. From 1.113 a server script's params.Dimension (a whole number, see Player.Dimension) plays it only for the players in that dimension (a player who joins later is at 0 and hears a loop only for 0). Returns a SoundHandle. */
	play(sound: string, params?: { volume?: number | undefined; pitch?: number | undefined; looped?: boolean | undefined; position?: Vector3 | undefined; attachTo?: Entity | undefined; radius?: number | undefined; fadeIn?: number | undefined; player?: Player | undefined; dimension?: number | undefined } | undefined): SoundHandle;
	/** Play one of the place's sounds as music: from a client script this player's, from a server script every player's, or only params.Player's. Each player has one music track: a new one crossfades from the old over FadeIn seconds (1 by default), and playing the track already playing only changes its Volume (0 to 2). Loops unless Looped is false. */
	playMusic(sound: string, params?: { volume?: number | undefined; looped?: boolean | undefined; fadeIn?: number | undefined; player?: Player | undefined } | undefined): void;
	/** Stop the music, fading it out over params.FadeOut seconds (0, the default, stops it at once). From a server script: every player's music, or only params.Player's. */
	stopMusic(params?: { fadeOut?: number | undefined; player?: Player | undefined } | undefined): void;
}
const Sounds: SoundsService;

/** Shared game values the server sets and everyone can read (score, round, phase). */
interface StateService {
	/** A value changed (fires on the server and on every client). */
	readonly changed: Signal<[key: string, value: any]>;
	/** The current value, or nil. */
	get(key: string): any;
	/** Call handler with the value now and every time it changes. The easy way to keep UI in sync. */
	observe(key: string, handler: (value: any) => void): Connection;
	/** Set a value for everyone. Numbers, strings, booleans, Vector3 and tables work. (server only) */
	set(key: string, value: any): void;
}
const State: StateService;

/** The library items (vehicles, weapons and script packages) this place stores, by the names its storage gives them. */
interface StorageService {
	/** The library item id (itm_u...) of the entry this place's storage declares under name. The name is case-sensitive. Pass the id to Vehicles:Spawn (a stored vehicle) or Backpack:Grant (a stored weapon): they accept only an id the place stores. Errors when the place's storage has no entry with that name. */
	get(name: string): string;
}
const Storage: StorageService;

/** Teams for a place: define them, put players on them, and decide whether teammates can hurt each other. The server decides everything; which team a player is on replicates, so client scripts and HUDs can read it. A team is named by its name (not case-sensitive) and has a color. Friendly fire is off by default: once a player is on a team, damage from a teammate is ignored until Teams.FriendlyFire is set to true. */
interface TeamsService {
	/** Whether players on the same team can hurt each other (false by default). When false, damage between teammates is ignored everywhere damage goes through the health system: weapons, melee, explosions and Player:TakeDamage. Hits from nobody, and a player's own hits, still count. Setting it is server only. */
	friendlyFire: boolean;
	/** Whether players on the same team bump into each other (true by default). Set it to false and teammates walk straight through one another -- handy for a crowded team base or a spawn room -- while enemies, players on no team and the world still collide as always. It works on whoever is on a team at the moment, so a player who changes team starts or stops colliding with their new mates at once. Setting it is server only. */
	teammatesCollide: boolean;
	/** A player joined, left or switched team, on the server and on every client. Arguments are the player, the old team, then the new team (team names; nil means no team). */
	readonly playerTeamChanged: Signal<[player: Player, old: string | undefined, new: string | undefined]>;
	/** Define a team. name is 1 to 32 characters and must be new. color is "#RRGGBB" (white when left out), for a HUD or a nameplate to use. Up to 16 teams. Example: Teams:Create("Red", "#E53935") (server only) */
	create(name: string, color?: string | undefined): void;
	/** The team's color as "#RRGGBB", or nil when there is no such team. */
	getColor(name: string): string | undefined;
	/** The players on the team right now (an empty list for a team nobody is on, or one that does not exist). */
	getPlayers(name: string): (Player)[];
	/** The names of the teams, in the order they were created. */
	list(): (string)[];
	/** Delete a team. Its players are taken off it first, so PlayerTeamChanged fires for each. (server only) */
	remove(name: string): void;
}
const Teams: TeamsService;

/** Clocks for scripts. */
interface TimeService {
	/** A high-precision timer in seconds, for measuring how long something takes. */
	readonly clock: number;
	/** Seconds since the game started, synced to the server's clock on every machine. */
	readonly now: number;
	/** The real-world time: seconds since 1 January 1970 UTC, with fractions. It is the server's clock on every machine: a client reads the server's time synced over the network, never the player's PC clock, so changing the PC clock does nothing. Survives restarts, so it suits daily rewards, streaks and "come back in 4 hours" timers; store it with DataStore and compare later. Decide rewards on the server: a client's copy can be off by a few hundredths of a second, and only before the server's time first arrives does a joining client read its own clock. Example: local hoursLeft = (lastClaim + 4 * 3600 - Time.Unix) / 3600 */
	readonly unix: number;
	/** The calendar date and time of a Unix time (Time.Unix when left out), in UTC. Month is 1-12, Day 1-31, Hour 0-23, Weekday 1 (Monday) to 7 (Sunday), YearDay 1-366; fractions of a second are dropped. For a time zone, add its offset first: Time:Date(Time.Unix - 5 * 3600) is New York in winter. Errors for a time before year 1 or after year 9999. Example: if Time:Date().Weekday == 6 then -- Saturday event */
	date(unix?: number): { year: number; month: number; day: number; hour: number; minute: number; second: number; weekday: number; yearDay: number };
	/** The Unix time of a UTC date, the reverse of Time:Date. Hour, Minute and Second default to 0. Every field must be a whole number in range (Day within its month); nothing rolls over, so add seconds to a Unix time instead. Errors otherwise. Example: local eventStart = Time:FromDate({Year = 2027, Month = 1, Day = 1, Hour = 18}) */
	fromDate(date: { year: number; month: number; day: number; hour?: number | undefined; minute?: number | undefined; second?: number | undefined }): number;
}
const Time: TimeService;

/** The local player's on-screen UI: a simple HUD line/toast, and the retained node tree behind real widgets. */
interface UIService {
	/** Whether the player wants captions shown. */
	readonly captions: boolean;
	/** Whether the player asked for a high-contrast presentation. */
	readonly highContrast: boolean;
	/** The player's current locale (e.g. "fr-CA"). */
	readonly locale: string;
	/** Whether the player asked for reduced motion. */
	readonly reducedMotion: boolean;
	/** The player's screen (client only), in dp, the unit of UI documents: 1920 by 1080 dp is not always that many pixels. The four Safe numbers are how far in from each edge a camera hole or a rounded corner reaches; they are 0 on a computer. A document is already kept inside them unless its body has the attribute mantle-full-screen. Read it again on UI.ScreenChanged. Example: local wide = UI.Screen.Width / UI.Screen.Height > 2 */
	readonly screen: { width: number; height: number; safeLeft: number; safeRight: number; safeTop: number; safeBottom: number };
	/** The player's platform text-scale preference (0.85-1.5). */
	readonly textScale: number;
	/** The player backed out of this place's modal UI (client only): they pressed Esc, or Start on a pad, while a modal node UI (UI:SetInputMode("modal") with a visible, enabled Button, Toggle or Prompt) was up. Mantle has already hidden every top-level node that held one, so input is back with the player; use this to tidy up, or call SetVisible(true) on a node to show it again. Documents do not fire it: UiDocument.Closed does. A third quick press (about 2 seconds) opens the game menu instead and does not fire it. Example: UI.BackedOut:Connect(function() panelOpen = false end) (client only) */
	readonly backedOut: Signal<[]>;
	/** UI.Screen changed (client only): the window was resized, the player changed the interface size, or the screen was turned round. Example: UI.ScreenChanged:Connect(layOut) (client only) */
	readonly screenChanged: Signal<[]>;
	/** The key to show for an action name. For a control registered with Input:RegisterControl it is the key on the player's current device, as they set it in Settings: "J" on a keyboard, "Back + B" on a pad (it changes when they rebind or switch device; Input.ControlLabelsChanged fires then). On a device with neither, such as a touch screen, it is the control's own label ("Dash"), which is what its button there says. Any other name returns itself. A Prompt node with that Action shows it too. (client only) */
	actionLabel(action: string): string;
	/** Create a new node: "frame", "text", "image", "button", "toggle", "list", "grid", "scroll" or "prompt". Nil means the per-script node budget (256) is exhausted. (client only) */
	create(kind: string): UiNode | undefined;
	/** Show one of the place's UI documents (a .rml file, as UI:OpenDocument opens) on a flat screen in the world that every player sees, players who join later included, and return it as an Entity: a scoreboard on a wall, a menu board, a screen over a stage. Server only. The screen is display only: it never takes the mouse or keys, and the document's emit() events go nowhere. props: Width and Height (the document's size in pixels, 512 by 256 by default, 16 to 2048 each), WorldWidth (how wide the screen is in the world, cm, 200 by default; its height follows the pixels), FaceCamera (turn to face each player's camera), Rotation (which way it faces otherwise, degrees as (pitch, yaw, roll): its picture shows on its +X side) and Data (the document's starting data, as UiDocument:SetData sets it). Change the data later with Entity:SetWorldPanelData. Errors when document is not a .rml file of the place. At most 16 exist at once in a place. Example: local board = UI:CreateWorldPanel("UI/scores.rml", Vector3.new(0, 500, 250), {Width = 800, Height = 400, WorldWidth = 400, Data = {title = "Scores"}}) (server only) */
	createWorldPanel(document: string, position: Vector3, props?: { width?: number | undefined; height?: number | undefined; worldWidth?: number | undefined; faceCamera?: boolean | undefined; rotation?: Vector3 | undefined; data?: Record<string, any> | undefined } | undefined): Entity;
	/** Format a number for display using the player's current locale. (client only) */
	formatNumber(value: number): string;
	/** Open one of the place's UI documents (a .rml file in its UI/ folder) on this player's screen. Mode is "modal" (the default: gameplay input stops, this place's own Input keys are silent, chat and the leaderboard key are off, and Esc, or Start on a pad, always closes it; three quick presses, within about 2 seconds, open the game menu over it instead, even if the place opens it again each time), "overlay" (play goes on; the mouse works on its controls) or "hud" (drawn only, never takes input). A modal document takes input over an overlay document and over a Pointer hold (Pointer picking waits while it is up), and gives it back when it closes. Modal documents stack: one opened while another is up goes on top, has the input, and is closed first by Esc or Start; the one under it then has input again. A modal UI:SetInputMode panel waits until the documents are closed. An unknown path or mode is an error, and so is opening on a server. Example: local shop = UI:OpenDocument("UI/shop.rml") (client only) */
	openDocument(path: string, mode?: string | undefined): UiDocument;
	/** Shows or hides Mantle's built-in HUD, which is on by default. part is "reticle", "ammo", "hotbar", "prompt" (the interaction prompt), "voice" (the voice line), "text" (UI:SetText lines and toasts), "minimap" (the minimap) or "all"; leave it out for all. "all" also hides the stats strip, notices, emote wheel and Placing's key instructions box. Your own UI (UI:Create, UI:OpenDocument) is never touched. A client script changes the local player's HUD (no player argument). A server script changes one player's, or everyone's now and later when player is left out; hides from the server and from the player's own scripts add up, and a change for everyone also resets earlier per-player changes of those parts. Example: UI:SetBuiltInHUD(false) for a cutscene, UI:SetBuiltInHUD(true) after. */
	setBuiltInHUD(enabled: boolean, part?: string | undefined, player?: Player | undefined): void;
	/** Force the mouse cursor on or off regardless of whether an interactive node is visible right now. Nil goes back to automatic: shown only while a modal UI (see SetInputMode) has a Button, a Toggle, or a Prompt with an action visible and enabled; an overlay UI shows no cursor, so the mouse keeps turning the camera. SetCursorVisible(true) shows it in either mode. A gamepad-only panel can call SetCursorVisible(false) to keep working through focus/Accept without ever drawing a cursor. (client only) */
	setCursorVisible(visible?: boolean | undefined): void;
	/** Choose what an interactive node (a Button, a Toggle, or a Prompt with an action) does to gameplay input while it is on screen. "overlay" (the default): no cursor shows, so the mouse keeps turning the camera, and the keyboard and gamepad stay with the game, so the player keeps moving; press the UI's buttons with a key binding in the script, or call UI:SetCursorVisible(true) to show a cursor. "modal": the cursor shows, the UI takes keyboard and gamepad focus, and movement, attack, look and gamepad input stop until the last interactive node is gone, then movement and look come back; a button held through it has to be pressed again. The player can always back out: Esc, or Start on a pad, hides every top-level node that holds a visible, enabled Button, Toggle or Prompt (plain labels and HUD pieces stay) and fires UI.BackedOut; show them again with SetVisible(true) if the place wants them back. With none left, Esc opens the game menu. Three quick presses (within about 2 seconds) always open the game menu over the UI, whatever the place does about the first two, even if it shows the nodes again each time; the third press does not fire UI.BackedOut. This place's own Input keys are silent while it is up, and chat and the leaderboard key are off. During a Pointer hold, picking waits while a modal panel is up and works again when it is hidden. One setting for all of this place's retained UI on the player's screen; a place's scripts share it, and it resets when they all stop. Any other mode is an error. Example: UI:SetInputMode("modal") (client only) */
	setInputMode(mode: string): void;
	/** Show text in a named HUD line (same slot replaces the previous text; empty text clears it). (client only) */
	setText(slot: string, text: string): void;
	/** Pop up a short message. (client only) */
	toast(text: string, seconds?: number | undefined): void;
}
const UI: UIService;

/** Spawn and seat cars: the vehicles in the place's storage (server), and read the car the local player drives (client). */
interface VehiclesService {
	/** The car's driver started boosting. (server only) */
	readonly boostStarted: Signal<[vehicle: Entity]>;
	/** The car's driver stopped boosting: let go of the key, ran out of boost, or the car lost its fuel or health. (server only) */
	readonly boostStopped: Signal<[vehicle: Entity]>;
	/** A trailer was coupled to the vehicle, by its driver's couple key or by Couple. trailer is nil when your scripts hold no Entity for it (GetTrailer gets one). Fires only for a vehicle your scripts hold as an Entity (Vehicles:Spawn, GetParked, GetTrailer, GetTowingVehicle). (server only) */
	readonly coupled: Signal<[vehicle: Entity, trailer: Entity | undefined]>;
	/** The car lost health: a crash, Damage, or SetHealth to a lower number. amount is how much it lost and health what it has left. Only fires for a car you spawned with Vehicles:Spawn, once health is on. (server only) */
	readonly damaged: Signal<[vehicle: Entity, amount: number, health: number]>;
	/** The car's health ran out. It cannot accelerate until it is repaired (Repair), so this is the moment to eject the driver, blow it up or remove it. (server only) */
	readonly destroyed: Signal<[vehicle: Entity]>;
	/** The car's fuel changed: it burns in steps of about a hundredth of MaxFuel, not every frame, or a script set or filled it. Arguments are the car, the old fuel, then the new. (server only) */
	readonly fuelChanged: Signal<[vehicle: Entity, old: number, new: number]>;
	/** The car ran out of fuel and cannot accelerate until it is refueled (Refuel). (server only) */
	readonly fuelEmpty: Signal<[vehicle: Entity]>;
	/** The car Vehicles:Spawn returned has been built and can be used: Seat, Lock, paint, livery, health, fuel and boost all work from here. The server builds spawned cars one per frame, so this fires a frame or more after Spawn (a burst of spawns takes that many frames). It fires once per spawn, also when the car was built at once. Connect before you Spawn or in the same script step; it only fires for a car you spawned with Vehicles:Spawn. (server only) */
	readonly ready: Signal<[vehicle: Entity]>;
	/** The rider of a pedalled vehicle (a bicycle) stood up on the pedals to sprint (Shift, or B on a gamepad, while pedalling with sprint left). Only fires for a vehicle a script holds (Vehicles:Spawn or Vehicles:GetParked). (server only) */
	readonly sprintStarted: Signal<[vehicle: Entity]>;
	/** The rider of a pedalled vehicle (a bicycle) sat back down: they let go of the key, stopped pedalling, got off, or the sprint ran out (Vehicles:GetSprintReserve reads 0). Only fires for a vehicle a script holds (Vehicles:Spawn or Vehicles:GetParked). (server only) */
	readonly sprintStopped: Signal<[vehicle: Entity]>;
	/** A trailer came off the vehicle. reason is "player" (the driver's couple key), "script" (Uncouple), "broken" (pulled or pushed past SetCouplingBreakForce), "destroyed" (the vehicle or the trailer was removed) or "fault" (the game let go of a coupling that had come apart). trailer is nil when your scripts hold no Entity for it. Fires only for a vehicle your scripts hold as an Entity. (server only) */
	readonly uncoupled: Signal<[vehicle: Entity, trailer: Entity | undefined, reason: string]>;
	/** Couple a trailer to the vehicle's hitch. With snap true, the trailer is first moved straight behind the vehicle with its coupler on the hitch: use it to spawn a ready rig. Without snap the trailer is coupled where it stands and drawn onto the hitch over a moment, so put it close behind first. Returns false, changing nothing, when the vehicle has no hitch, the trailer is not a trailer, the hitch and the trailer's coupler are different kinds (a fifth wheel and a ball: see GetHitchType and GetCouplerType), either one is coupled already, or the loaded trailer weighs more than five times the vehicle. A script can couple a locked coupling (SetCouplingLocked). Fires Vehicles.Coupled. (server only) */
	couple(vehicle: Entity, trailer: Entity, snap?: boolean): boolean;
	/** Take amount of health off the car (never below 0) and return the health it has left. Fires Vehicles.Damaged, and Vehicles.Destroyed if it reaches 0. Turn health on first with SetHealthEnabled. (server only) */
	damage(vehicle: Entity, amount: number): number;
	/** Drop the boat's anchor where its bow is: it then holds its spot, swinging a little on 3 m of slack, until it is raised. Its driver can also drop and raise it from the seat (R / right shoulder). A place can anchor its boats when it spawns them. Returns false, and nothing changes, when the entity is not a boat, is out of the water, or is moving at 5 km/h or faster; true also when it was already anchored. (server only) */
	dropAnchor(vehicle: Entity): boolean;
	/** Put the player back on foot beside the car they are driving. Returns false when they are not driving, the car is still moving, or there is nowhere beside it to stand. (server only) */
	eject(player: Player): boolean;
	/** How far the trailer has swung from straight behind, in degrees: 0 straight, positive with the trailer to the right, negative to the left. Give it the towing vehicle or the trailer; 0 when not coupled. Watch it for a jackknife warning. Errors if the entity is not a vehicle or no longer exists. (server only) */
	getArticulation(vehicle: Entity): number;
	/** Which of the car's differentials its driver has locked: "off", "rear", "front" or "frontAndRear". Errors if the entity is not a vehicle or no longer exists. (server only) */
	getAxleLock(vehicle: Entity): string;
	/** An electric car's usable battery, in kWh: what a full tank (MaxFuel) stands for. nil on a combustion car. (server only) */
	getBatteryCapacity(vehicle: Entity): number | undefined;
	/** The boost the car has left, from 0 to MaxBoost. (server only) */
	getBoost(vehicle: Entity): number;
	/** How much boost is used each second while the driver boosts (25 unless you change it). (server only) */
	getBoostDrain(vehicle: Entity): number;
	/** The turbo's or supercharger's boost now, in psi: 0 at idle or with the throttle shut, up to GetMaxBoostPressure at full throttle from the car's spool rpm up (a turbo takes a moment to get there). 0 for a car without one. For a boost gauge on the driver's screen read GetLocalBoostPressure in a client script instead. (server only) */
	getBoostPressure(vehicle: Entity): number;
	/** How much boost comes back each second while the driver is not boosting (10 unless you change it). (server only) */
	getBoostRegen(vehicle: Entity): number;
	/** How hard the boost pushes, from 0 (nothing) to 1 (the hardest it can; about 18 m/s of extra speed every second). 0.5 unless you change it. (server only) */
	getBoostStrength(vehicle: Entity): number;
	/** How fast the rider of a pedalled vehicle (a bicycle) turns the cranks now, in rpm (turns a minute). 0 while they freewheel (roll without pedalling) or walk it backwards. nil for a vehicle that is not pedalled. Errors if the entity is not a vehicle or no longer exists. (server only) */
	getCadence(vehicle: Entity): number | undefined;
	/** The cargo a trailer carries, in kg; 0 for a vehicle that is not a trailer. Errors if the entity is not a vehicle or no longer exists. (server only) */
	getCargoMass(trailer: Entity): number;
	/** How full the car's tank is, from 0 to 100: Fuel over MaxFuel. On an electric car that is its battery's charge. nil while the car has no fuel (SetFuelEnabled). Example: print(math.floor(Vehicles:GetChargePercent(car)) .. "%") (server only) */
	getChargePercent(vehicle: Entity): number | undefined;
	/** A trailer's coupler: "fifthWheel" (a semi trailer's kingpin) or "ball" (a ball socket), or nil when the vehicle is not a trailer. It couples only to a hitch of the same kind (GetHitchType). Errors if the entity is not a vehicle or no longer exists. (server only) */
	getCouplerType(trailer: Entity): string | undefined;
	/** The break force set with SetCouplingBreakForce, in newtons, or nil when the coupling never breaks. Errors if the entity is not a vehicle or no longer exists. (server only) */
	getCouplingBreakForce(vehicle: Entity): number | undefined;
	/** What turns the car's wheels: "combustion" (an engine and a gearbox) or "electric" (a motor with full pull from a standstill, one gear, regenerative braking and a battery). (server only) */
	getDriveType(vehicle: Entity): string;
	/** The engine's revs per minute now, or an electric car's motor's (0 at a standstill: a motor has no idle). For a rev counter. (server only) */
	getEngineRPM(vehicle: Entity): number;
	/** The vehicle's engine size in cc (cubic centimeters), as its creator picked it: a motorcycle's 125, 300, 600, 1000 or 1800 cc engine. nil when the vehicle does not give one (cars, aircraft) and for anything that is not a vehicle. Errors if the entity no longer exists. (server only) */
	getEngineSize(vehicle: Entity): number | undefined;
	/** What a plane or helicopter is doing: airspeed and verticalSpeed (cm/s, up positive), altitude (its height in the world, cm: the air thins with it, from world height 0), heightAboveGround (a helicopter's rotor over the ground, cm; nil past one rotor diameter), throttle (0 to 1; a helicopter's collective), a helicopter's inGroundEffect (the ground cushion is helping lift) and inVortexRing (it is sinking into its own downwash and losing lift), and assists (a helicopter's level, heightHold and yawHold, as its creator set them). A plane's (1.104): angleOfAttack (its wing's, degrees), stalled (past its stall angle), stallWarning (past 90% of it: draw your own warning), thrust (0 to 1, what its engines make: a jet spools up behind the throttle), afterburner (a jet with one: lit) and assists stallProtection and coordinatedTurns. Nil when the entity is not a plane or a helicopter. (server only) */
	getFlightInfo(vehicle: Entity): { airspeed: number; verticalSpeed: number; altitude: number; heightAboveGround?: number | undefined; throttle: number; inGroundEffect?: boolean | undefined; inVortexRing?: boolean | undefined; angleOfAttack?: number | undefined; stalled?: boolean | undefined; stallWarning?: boolean | undefined; thrust?: number | undefined; afterburner?: boolean | undefined; assists: { level?: boolean | undefined; heightHold?: boolean | undefined; yawHold?: boolean | undefined; stallProtection?: boolean | undefined; coordinatedTurns?: boolean | undefined } } | undefined;
	/** The fuel in the tank, from 0 to MaxFuel. (server only) */
	getFuel(vehicle: Entity): number;
	/** How much fuel the car burns each second while it is driven and moving (1 unless you change it). An electric car ignores it: its battery drains by the power its motor gives (see GetChargePercent). (server only) */
	getFuelConsumption(vehicle: Entity): number;
	/** The car's gear as the simulation has it: -1 reverse, 0 neutral (also mid-shift), 1 and up forward; 0 for an aircraft or a hovercraft. Errors if the entity is not a vehicle or no longer exists. (server only) */
	getGear(vehicle: Entity): number;
	/** The headlight color set with SetHeadlightColor as "#RRGGBB". Nil when the car has its own headlights or the entity is not a car. (server only) */
	getHeadlightColor(vehicle: Entity): string | undefined;
	/** The car's health, from 0 to MaxHealth. It only changes while health is on. (server only) */
	getHealth(vehicle: Entity): number;
	/** The vehicle's hitch: "fifthWheel" (a semi truck's) or "ball" (a tow ball), or nil when it has none and cannot tow. A vehicle only couples a trailer whose coupler is the same kind (GetCouplerType). Errors if the entity is not a vehicle or no longer exists. (server only) */
	getHitchType(vehicle: Entity): string | undefined;
	/** The car's engine induction: "turbo" (boost that builds with the revs and takes a moment to arrive), "supercharger" (boost that follows the revs at once) or "none". The car's own (engine.induction in its vehicle file) unless a script changed it with SetInduction. Errors if the entity is not a vehicle. (server only) */
	getInduction(vehicle: Entity): string;
	/** How far a motorcycle leans now, in degrees: positive leaning right, negative left, 0 upright. A motorcycle leans into the turn it makes, as far as its speed and the turn need, up to its max lean. nil for anything that is not a motorcycle. Errors if the entity no longer exists. (server only) */
	getLeanAngle(vehicle: Entity): number | undefined;
	/** The script's word on a light: "on", "off" or "auto" (the game decides). light is "head", "rear", "reverse", "left" or "right". Errors if the entity is not a car or no longer exists. (server only) */
	getLights(vehicle: Entity, light: string): string;
	/** The names of the car's liveries, in the order SetLivery counts them: the first name is livery index 0, the next is 1, and so on. A name is what the vehicle's creator called it, or "Livery 1", "Livery 2" and so on for one without a name. The list is empty for a car published with no liveries, for the built-in cars, and for an entity that is not a car. (server only) */
	getLiveries(vehicle: Entity): (string)[];
	/** How far the trailer behind the local player's vehicle has swung from straight, in degrees (Vehicles:GetArticulation's: + to the right). For a jackknife warning. nil while the local player is not driving, or tows no trailer. (client only) */
	getLocalArticulation(): number | undefined;
	/** Which differentials the local player has locked in the car they drive: "off", "rear", "front" or "frontAndRear". "off" in a car without lockable differentials. nil while the local player is not driving. (client only) */
	getLocalAxleLock(): string | undefined;
	/** The usable battery of the electric car the local player drives, in kWh (Vehicles:GetBatteryCapacity's): what a full tank stands for. nil while the local player is not driving, or drives a combustion vehicle. (client only) */
	getLocalBatteryCapacity(): number | undefined;
	/** The boost the vehicle the local player drives has left, from 0 to GetLocalMaxBoost (Vehicles:GetBoost's; a script-enabled boost, not a turbo's pressure). nil while the local player is not driving, or while its boost is off (SetBoostEnabled). (client only) */
	getLocalBoost(): number | undefined;
	/** The boost of the car the local player is driving, in psi: 0 at idle or off the throttle, up to GetLocalMaxBoostPressure at full throttle once the revs are up (a turbo takes a moment to build it; a supercharger has it at once). Read it every frame to draw a boost gauge. nil while the local player is not driving, or drives a car without a turbo or supercharger. (client only) */
	getLocalBoostPressure(): number | undefined;
	/** How fast the local player turns the cranks of the pedalled vehicle (a bicycle) they ride, in rpm (Vehicles:GetCadence's unit): 0 while they freewheel or walk it backwards. nil while the local player is not riding a pedalled vehicle. Works on a client script; read it every frame for a cadence readout. (client only) */
	getLocalCadence(): number | undefined;
	/** The cargo in the trailer behind the local player's vehicle, in kg (Vehicles:GetCargoMass of that trailer). nil while the local player is not driving, or tows no trailer. (client only) */
	getLocalCargoMass(): number | undefined;
	/** How full the tank of the vehicle the local player drives is, from 0 to 100 (Vehicles:GetChargePercent's): an electric car's battery charge, or a fuel gauge on any other. nil while the local player is not driving, or while its fuel is off. Example: label.Text = math.floor(Vehicles:GetLocalChargePercent() or 0) .. "%" (client only) */
	getLocalChargePercent(): number | undefined;
	/** For the vehicle the local player is driving: "coupled" when it tows a trailer, "inRange" when a trailer is in place and the couple key would couple it now, and "none" otherwise, also on foot. There is no built-in prompt: read this every frame to draw your own. (client only) */
	getLocalCouplingState(): string;
	/** What turns the wheels of the vehicle the local player drives: "electric" (a motor and a battery) or "combustion" (Vehicles:GetDriveType's). nil while the local player is not driving. (client only) */
	getLocalDriveType(): string | undefined;
	/** The engine's revs per minute in the vehicle the local player drives (Vehicles:GetEngineRPM's), or an electric car's motor's (0 at a standstill: a motor has no idle). For a rev counter: read it every frame. nil while the local player is not driving. (client only) */
	getLocalEngineRPM(): number | undefined;
	/** The engine size in cc of the vehicle the local player drives, as its creator picked it (Vehicles:GetEngineSize's: a motorcycle's 125 to 1800). nil while the local player is not driving, or the vehicle gives none. (client only) */
	getLocalEngineSize(): number | undefined;
	/** GetFlightInfo for the plane or helicopter the local player is flying, for a place that draws its own instruments. Nil while the local player is not flying one. (client only) */
	getLocalFlightInfo(): { airspeed: number; verticalSpeed: number; altitude: number; heightAboveGround?: number | undefined; throttle: number; inGroundEffect?: boolean | undefined; inVortexRing?: boolean | undefined; angleOfAttack?: number | undefined; stalled?: boolean | undefined; stallWarning?: boolean | undefined; thrust?: number | undefined; afterburner?: boolean | undefined; assists: { level?: boolean | undefined; heightHold?: boolean | undefined; yawHold?: boolean | undefined; stallProtection?: boolean | undefined; coordinatedTurns?: boolean | undefined } } | undefined;
	/** The fuel in the tank of the vehicle the local player drives, from 0 to GetLocalMaxFuel (Vehicles:GetFuel's); an electric car's battery charge in the same units. nil while the local player is not driving, or while the vehicle's fuel is off (SetFuelEnabled). It moves in steps of 1% of a full tank. (client only) */
	getLocalFuel(): number | undefined;
	/** The gear of the car the local player is driving: -1 reverse, 0 neutral (also for the moment a shift goes through neutral), 1 and up forward. Works whether the car shifts itself or the player shifts by hand, so a place can draw its own gear readout. nil while the local player is not driving, or drives an aircraft or a hovercraft (no gearbox). (client only) */
	getLocalGear(): number | undefined;
	/** The health of the vehicle the local player drives, from 0 to GetLocalMaxHealth (Vehicles:GetHealth's). nil while the local player is not driving, or while the vehicle's health is off (SetHealthEnabled), so a health bar can hide. (client only) */
	getLocalHealth(): number | undefined;
	/** The engine induction of the car the local player drives: "turbo", "supercharger" or "none" (Vehicles:GetInduction's). nil while the local player is not driving. (client only) */
	getLocalInduction(): string | undefined;
	/** How far the motorcycle the local player is riding leans now, in degrees (Vehicles:GetLeanAngle's sign: positive right). nil while the local player is not riding a motorcycle. Works on a client script; read it every frame for a lean readout. (client only) */
	getLocalLeanAngle(): number | undefined;
	/** Whether the car the local player drives is in low range (its transfer case's low gearing, for crawling and steep climbs). false in a car without a low range, an aircraft or a hovercraft. nil while the local player is not driving. (client only) */
	getLocalLowRange(): boolean | undefined;
	/** A full boost of the vehicle the local player drives (Vehicles:GetMaxBoost's). nil while the local player is not driving, or while its boost is off. (client only) */
	getLocalMaxBoost(): number | undefined;
	/** The most boost the local player's car makes, in psi (its own, or what a server script set with SetMaxBoostPressure): the top of a boost gauge's scale. nil while the local player is not driving, or drives a car without a turbo or supercharger. (client only) */
	getLocalMaxBoostPressure(): number | undefined;
	/** The most cargo the trailer behind the local player's vehicle takes now, in kg (Vehicles:GetMaxCargoMass of that trailer). nil while the local player is not driving, or tows no trailer. (client only) */
	getLocalMaxCargoMass(): number | undefined;
	/** A full tank of the vehicle the local player drives (Vehicles:GetMaxFuel's). nil while the local player is not driving, or while its fuel is off. (client only) */
	getLocalMaxFuel(): number | undefined;
	/** The most health the vehicle the local player drives can have (Vehicles:GetMaxHealth's): the full mark of a health bar. nil while the local player is not driving, or while the vehicle's health is off. (client only) */
	getLocalMaxHealth(): number | undefined;
	/** How far the boat the local player drives is up on plane, from 0 to 1 (Vehicles:GetPlaningShare's). nil while the local player is not driving a boat. (client only) */
	getLocalPlaningShare(): number | undefined;
	/** How hard the electric car the local player drives slows itself off the throttle, in g (Vehicles:GetRegenBraking's). nil while the local player is not driving, or drives a combustion vehicle. (client only) */
	getLocalRegenBraking(): number | undefined;
	/** How hard the local player pushes the pedals of the bicycle they ride, in watts (Vehicles:GetRiderPower's). nil while the local player is not riding a pedalled vehicle. (client only) */
	getLocalRiderPower(): number | undefined;
	/** The power the local player keeps up at full effort on the bicycle they ride, in watts (Vehicles:GetRiderPowerLimit's). nil while the local player is not riding a pedalled vehicle. (client only) */
	getLocalRiderPowerLimit(): number | undefined;
	/** The speed of the vehicle the local player is driving, in centimeters per second (Vehicles:GetSpeed's unit; multiply by 0.036 for km/h): its whole velocity, so it is not negative in reverse. nil while the local player is not driving a vehicle. Works on a client script, where Vehicles:GetSpeed does not; read it every frame to draw a speedometer. (client only) */
	getLocalSpeed(): number | undefined;
	/** How much sprint the local player has left on the pedalled vehicle (a bicycle) they ride, from 0 to 100 (percent of a full reserve, Vehicles:GetSprintReserve's unit; 0 for a vehicle with no sprint). nil while the local player is not riding a pedalled vehicle. Works on a client script; read it every frame for a sprint bar. (client only) */
	getLocalSprintReserve(): number | undefined;
	/** How much of the hull of the boat the local player drives is under the water, from 0 to 1 (Vehicles:GetSubmergedShare's). nil while the local player is not driving a boat. (client only) */
	getLocalSubmergedShare(): number | undefined;
	/** The throttle of the aircraft the local player is flying, from 0 to 1; for a helicopter it is the collective. nil while the local player is not flying a plane or a helicopter (a car has no throttle lever; read its speed instead). (client only) */
	getLocalThrottle(): number | undefined;
	/** How fast one track of the tank or bulldozer the local player is driving is running, in centimeters per second (Vehicles:GetSpeed's unit): side is "left" or "right". Positive while the belt runs forward and negative while it runs backward; the same numbers as the server's Vehicles:GetTrackSpeed. nil while the local player is not driving a vehicle, or drives one without tracks. Errors if side is not "left" or "right". (client only) */
	getLocalTrackSpeed(side: string): number | undefined;
	/** The speed through the water of the boat the local player drives, in centimeters per second along its hull (Vehicles:GetWaterSpeed's: a river's current taken off, negative going astern). nil while the local player is not driving a boat. (client only) */
	getLocalWaterSpeed(): number | undefined;
	/** Whether the car is in low range, as its driver set it; false for a car without a low range. Errors if the entity is not a vehicle or no longer exists. (server only) */
	getLowRange(vehicle: Entity): boolean;
	/** The most boost the car can store (100 unless you change it). (server only) */
	getMaxBoost(vehicle: Entity): number;
	/** The most boost the car's turbo or supercharger makes now, in psi: the car's own unless a script changed it with SetMaxBoostPressure. 0 for a car without one. (server only) */
	getMaxBoostPressure(vehicle: Entity): number;
	/** The most cargo the trailer takes, in kg: its own limit, or less while it is coupled to a vehicle too light to pull that much. 0 for a vehicle that is not a trailer. Errors if the entity is not a vehicle or no longer exists. (server only) */
	getMaxCargoMass(trailer: Entity): number;
	/** The tank's size (100 unless you change it). (server only) */
	getMaxFuel(vehicle: Entity): number;
	/** The most health the car can have (100 unless you change it). (server only) */
	getMaxHealth(vehicle: Entity): number;
	/** The parts of the car that open, those it has of "driverDoor", "passengerDoor", "rearLeftDoor", "rearRightDoor", "hood" and "trunk", in that order. A two-door car has no rear doors; a car its creator gave no hood hinge has no hood. Nil when the entity is not a car. (server only) */
	getOpenableParts(vehicle: Entity): (string)[] | undefined;
	/** A layer's finish name ("gloss", "metallic", "pearl", "matte", "satin", "metal", "chrome", "trim", "carbon", "brushed", "sandblast", "anodized", "leather", "perforated", "suede", "fabric", "woven", "carpet", "plastic_smooth", "plastic_grain", "plastic_soft", "wood" or "soft_rubber"): the one set, or the car's own (a car's usual body paint reads "metallic"). Nil when the entity is not a car or the car has no paint on that layer. (server only) */
	getPaintFinish(vehicle: Entity, layer: string): string | undefined;
	/** A layer's color as "#RRGGBB": the one set, or the color the car was published with. Save it to restore a car's look later. Nil when the entity is not a car or the car has no paint on that layer. (server only) */
	getPaintLayerColor(vehicle: Entity, layer: string): string | undefined;
	/** The car's whole paint as one table: for each layer it has (primary, secondary, wheels, interior, dashboard), {color = "#RRGGBB", finish = "gloss"...}, and pearl = "#RRGGBB" when it has body paint. Save it (a DataStore takes tables) and put it back with SetPaintLook. Nil when the entity is not a car or has no paint. (server only) */
	getPaintLook(vehicle: Entity): { primary?: { color: string; finish: string } | undefined; secondary?: { color: string; finish: string } | undefined; wheels?: { color: string; finish: string } | undefined; interior?: { color: string; finish: string } | undefined; dashboard?: { color: string; finish: string } | undefined; pearl?: string | undefined } | undefined;
	/** The names of the looks a layer can wear with SetPaintPreset, in the order they are listed: layer is "primary", "secondary", "wheels", "interior" or "dashboard". A look is a color and a finish (a pearl look also has a pearl color), such as "silver_pearl" or "gold". (server only) */
	getPaintPresets(layer: string): (string)[];
	/** The car a VehicleSpawn entity keeps parked, as an Entity every Vehicles member takes (World:FindFirst finds the VehicleSpawn by its name). Returns nil while the spawn has no car standing: it is turned off, its car was destroyed and is waiting to come back, or the car is still being built, so ask again later. A car that comes back after a respawn is a new Entity: ask again. Errors if the entity is not a VehicleSpawn or no longer exists. (server only) */
	getParked(spawn: Entity): Entity | undefined;
	/** Where someone stands to open one of the car's parts, where the car is now: position is on the ground beside the part, and yaw (degrees) the way they face it. In front of the hood, behind the trunk, a step out from a door. Use it to check that a player is at the part, or to walk an NPC there. Nil when the entity is not a car or the car does not have that part. (server only) */
	getPartStandSpot(vehicle: Entity, part: string): { position: Vector3; yaw: number } | undefined;
	/** How far the boat is up on plane, from 0 to 1: its speed through the water over its planing speed while its hull is in the water, so 1 is Vehicles:IsOnPlane. 0 at rest, going astern, or out of the water (in the air off a wave). nil when the entity is not a boat. (server only) */
	getPlaningShare(vehicle: Entity): number | undefined;
	/** How hard an electric car slows itself when its driver lets off the throttle, in g (0.2 is a firm lift-off; 0 coasts). The car's own unless SetRegenBraking changed it. nil on a combustion car. (server only) */
	getRegenBraking(vehicle: Entity): number | undefined;
	/** How hard the rider of a pedalled vehicle (a bicycle) pushes now, in watts: 0 while they freewheel, up to GetRiderPowerLimit while they pedal at full effort, and more while they sprint. nil for a vehicle that is not pedalled. Errors if the entity is not a vehicle or no longer exists. (server only) */
	getRiderPower(vehicle: Entity): number | undefined;
	/** The power the rider of a pedalled vehicle (a bicycle) keeps up at full effort, in watts: the one a script set with SetRiderPowerLimit, or the vehicle's own. A sprint goes above it while the sprint reserve lasts. nil for a vehicle that is not pedalled. Errors if the entity is not a vehicle or no longer exists. (server only) */
	getRiderPowerLimit(vehicle: Entity): number | undefined;
	/** A hovercraft's slide assist scale (SetSlideAssist; 1 unless a script changed it), or nil for anything but a hovercraft. (server only) */
	getSlideAssist(vehicle: Entity): number | undefined;
	/** The car's speed in centimeters per second, as the simulation reports it. Errors if the entity is not a car or no longer exists. (server only) */
	getSpeed(vehicle: Entity): number;
	/** How much sprint the rider of a pedalled vehicle (a bicycle) has left, from 0 to 100 (percent of a full reserve). It runs down while they sprint and fills again while they ride under their power limit; 0 for a vehicle with no sprint. nil for a vehicle that is not pedalled. Errors if the entity is not a vehicle or no longer exists. (server only) */
	getSprintReserve(vehicle: Entity): number | undefined;
	/** How much of the boat's hull is under the water, from 0 (out of it: aground, or in the air off a wave) to 1 (afloat at rest). It drops as the boat gets up on plane. nil when the entity is not a boat. (server only) */
	getSubmergedShare(vehicle: Entity): number | undefined;
	/** The vehicle towing this trailer, or nil when it is not coupled. Errors if the entity is not a vehicle or no longer exists. (server only) */
	getTowingVehicle(trailer: Entity): Entity | undefined;
	/** How fast one track of a tank or a bulldozer is running, in centimeters per second (Vehicles:GetSpeed's unit): side is "left" or "right". Positive while the belt runs forward and negative while it runs backward, so the two differ while the vehicle turns, and are opposite while it spins on the spot. Errors if side is not "left" or "right", the entity is not a vehicle or no longer exists, or the vehicle is not tracked (check with Vehicles:IsTracked). (server only) */
	getTrackSpeed(vehicle: Entity, side: string): number;
	/** The trailer the vehicle is towing, or nil when it tows nothing. Errors if the entity is not a vehicle or no longer exists. (server only) */
	getTrailer(vehicle: Entity): Entity | undefined;
	/** The underglow color set with SetUnderglow as "#RRGGBB". Nil when the underglow is off or the entity is not a car. (server only) */
	getUnderglow(vehicle: Entity): string | undefined;
	/** The boat's speed through the water along its hull, in centimeters per second (Vehicles:GetSpeed's unit; multiply by 0.036 for km/h): a river's current is taken off, so a boat drifting with the current reads 0, and it is negative going astern. nil when the entity is not a boat. (server only) */
	getWaterSpeed(vehicle: Entity): number | undefined;
	/** The names of the wheels the car can wear: "stock" (its own wheels) first, then the wheels in the place's Storage, in Storage order. A car whose wheels are part of its body cannot swap and lists only "stock". Empty when the entity is not a car. (server only) */
	getWheelOptions(vehicle: Entity): (string)[];
	/** The name of the wheels the car wears now ("stock" for its own). Save it to restore a car's look later. Nil when the entity is not a car. (server only) */
	getWheels(vehicle: Entity): string | undefined;
	/** The car's window tint level, 0 to 4 (see SetWindowTint). Nil when the entity is not a car. (server only) */
	getWindowTint(vehicle: Entity): number | undefined;
	/** Whether the car has paint on the layer ("primary", "secondary", "pearl", "wheels", "interior" or "dashboard"). The pearl is part of the primary paint. Cars differ: only layers their model gives color to exist, so ask before offering a color picker. (server only) */
	hasPaintLayer(vehicle: Entity, layer: string): boolean;
	/** Whether the boat's anchor is down. nil when the entity is not a boat. (server only) */
	isAnchored(vehicle: Entity): boolean | undefined;
	/** Whether the car has a boost (SetBoostEnabled). (server only) */
	isBoostEnabled(vehicle: Entity): boolean;
	/** Whether the car's driver is boosting right now. (server only) */
	isBoosting(vehicle: Entity): boolean;
	/** Whether the vehicle's coupling is locked (SetCouplingLocked). Errors if the entity is not a vehicle or no longer exists. (server only) */
	isCouplingLocked(vehicle: Entity): boolean;
	/** Whether the car has health on and none left. (server only) */
	isDestroyed(vehicle: Entity): boolean;
	/** Whether the car has a fuel tank and it is empty. (server only) */
	isFuelEmpty(vehicle: Entity): boolean;
	/** Whether the car has a fuel tank (SetFuelEnabled). (server only) */
	isFuelEnabled(vehicle: Entity): boolean;
	/** Whether the car has health (SetHealthEnabled). (server only) */
	isHealthEnabled(vehicle: Entity): boolean;
	/** Whether a light is lit now, whoever decided it: the script's word, the J key, night, braking, reverse or the driver's signal keys. A signal counts as lit through its whole blink. light is "head", "rear", "reverse", "left", "right" or "signals" (either side). Errors if the entity is not a car or no longer exists. (server only) */
	isLightOn(vehicle: Entity, light: string): boolean;
	/** Whether the boat the local player is driving has its anchor down (its driver drops and raises it with R or the right shoulder button). nil while the local player is not driving a boat. (client only) */
	isLocalAnchored(): boolean | undefined;
	/** Whether the vehicle the local player is driving is a boat or a jet ski (true), rather than a car or an aircraft (false). nil while the local player is not driving a vehicle. (client only) */
	isLocalBoat(): boolean | undefined;
	/** Whether the vehicle the local player drives is boosting now (Vehicles:IsBoosting's). nil while the local player is not driving, or while its boost is off. (client only) */
	isLocalBoosting(): boolean | undefined;
	/** Whether the vehicle the local player is in is destroyed (its health is on and down to 0; Vehicles:IsDestroyed's). nil while the local player is not driving. (client only) */
	isLocalDestroyed(): boolean | undefined;
	/** Whether the vehicle the local player drives has run dry (its fuel is on and at 0; Vehicles:IsFuelEmpty's). nil while the local player is not driving. (client only) */
	isLocalFuelEmpty(): boolean | undefined;
	/** Whether the vehicle the local player is driving is a helicopter (true), rather than a car or a plane (false); a readout uses it to label GetLocalThrottle "collective" instead of "throttle". nil while the local player is not driving a vehicle. (client only) */
	isLocalHelicopter(): boolean | undefined;
	/** Whether the local player shifts gears by hand in the car they drive: their Manual shifting setting is on and the place and the car allow it (SetManualShiftingAllowed). false in an automatic car, an aircraft or a hovercraft. nil while the local player is not driving. (client only) */
	isLocalManual(): boolean | undefined;
	/** Whether the boat the local player drives is up on plane (Vehicles:IsOnPlane's). nil while the local player is not driving a boat. (client only) */
	isLocalOnPlane(): boolean | undefined;
	/** Whether the local player is holding reverse in the vehicle they drive: true as soon as reverse engages, even at a standstill, so a gear readout (D, N, R) can show R. false in an aircraft, which has no reverse. nil while the local player is not driving a vehicle. (client only) */
	isLocalReversing(): boolean | undefined;
	/** Whether the car is locked. A locked car opens only for the last player who drove it: anyone else's vehicle key rattles the door, and holding the key breaks in -- the window on that side breaks, the car unlocks, and it must be hotwired before it starts. The lock stays when the driver gets out, and its driver can also lock and unlock it from the seat (L / D-pad left). Errors if the entity is not a car or no longer exists. (server only) */
	isLocked(vehicle: Entity): boolean;
	/** Whether the car's driver may shift gears by hand: the place's rule and the car's (SetManualShiftingAllowed) together. Errors if the entity is not a vehicle or no longer exists. (server only) */
	isManualShiftingAllowed(vehicle: Entity): boolean;
	/** Whether the boat is fully up on plane: in the water and at or past its planing speed, riding on top of the water instead of pushing through it. nil when the entity is not a boat. (server only) */
	isOnPlane(vehicle: Entity): boolean | undefined;
	/** Whether one of the car's parts is open (see SetPartOpen). Nil when the entity is not a car or the car does not have that part. (server only) */
	isPartOpen(vehicle: Entity, part: string): boolean | undefined;
	/** Whether the car's driver may repaint it with the paint key: the place's rule and the car's (SetRepaintAllowed) together. Errors if the entity is not a vehicle or no longer exists. (server only) */
	isRepaintAllowed(vehicle: Entity): boolean;
	/** Whether the vehicle runs on tracks: true for a tank or a bulldozer, false for any other vehicle (a car, a plane, a helicopter). Errors if the entity is not a vehicle or no longer exists. (server only) */
	isTracked(vehicle: Entity): boolean;
	/** Whether the vehicle is a trailer (its vehicle was made with the trailer movement type). Errors if the entity is not a vehicle or no longer exists. (server only) */
	isTrailer(vehicle: Entity): boolean;
	/** Lock the car. A locked car opens only for the last player who drove it: anyone else's vehicle key rattles the door, and holding the key breaks in -- the window on that side breaks, the car unlocks, and it must be hotwired before it starts. The lock stays when the driver gets out, and its driver can also lock and unlock it from the seat (L / D-pad left). Returns false when the entity is not a car. (server only) */
	lock(vehicle: Entity): boolean;
	/** Raise the boat's anchor, so it drifts with the water again. Returns false when the entity is not a boat; true also when the anchor was already up. (server only) */
	raiseAnchor(vehicle: Entity): boolean;
	/** Put amount of fuel in the tank (never above MaxFuel), or fill it when you leave amount out. Returns the fuel in the tank now. On an electric car this charges its battery. Example: Vehicles:Refuel(car, 20) (server only) */
	refuel(vehicle: Entity, amount?: number): number;
	/** Give the car amount of health back (never above MaxHealth), or all of it when you leave amount out. Returns the health it has now. A destroyed car drives again once it has any health. (server only) */
	repair(vehicle: Entity, amount?: number): number;
	/** Put the player in the driver's seat, through the same checks as walking up and pressing the prompt: the player must be on foot, alive, near the car with a clear line to the seat, and the seat must be empty. Returns false when any of that refuses. (server only) */
	seat(vehicle: Entity, player: Player): boolean;
	/** Set the boost left, clamped to 0..MaxBoost. (server only) */
	setBoost(vehicle: Entity, boost: number): void;
	/** Set how much boost is used each second while the driver boosts, from 0 up. (server only) */
	setBoostDrain(vehicle: Entity, perSecond: number): void;
	/** Give the car a boost (true) or take it away (false). Off for every car until you turn it on. With boost on, its driver holds Shift (B on a gamepad) to push the car forward harder. Boost drains at BoostDrain a second while it pushes and comes back at BoostRegen a second when it does not. It starts full (MaxBoost, 100 unless you change it). A destroyed car or one with no fuel cannot boost. (server only) */
	setBoostEnabled(vehicle: Entity, enabled: boolean): void;
	/** Set how much boost comes back each second, from 0 up. 0 means a used boost never comes back by itself. (server only) */
	setBoostRegen(vehicle: Entity, perSecond: number): void;
	/** Set how hard the boost pushes, from 0 (nothing) to 1 (the hardest it can). (server only) */
	setBoostStrength(vehicle: Entity, strength: number): void;
	/** Load a trailer with kg of cargo. It is kept between 0 and what the trailer takes (GetMaxCargoMass), so read GetCargoMass to see what it got. The trailer gets heavier and its weight moves toward the load, for every player. Returns false when the entity is not a trailer. (server only) */
	setCargoMass(trailer: Entity, kg: number): boolean;
	/** How hard a pull or push at the hitch breaks the coupling, in newtons, set on the towing vehicle. Past it the trailer comes off and Vehicles.Uncoupled fires with the reason "broken". nil or 0 means it never breaks, which is how every vehicle starts. Any other value is at least 10000 (a lower one is raised to it), so a typo can't drop a trailer on the first bump. It stays when the vehicle couples another trailer. Returns false when the entity is not a vehicle with a hitch. (server only) */
	setCouplingBreakForce(vehicle: Entity, newtons?: number | undefined): boolean;
	/** Lock (true) or unlock (false) the vehicle's coupling. While the towing vehicle or its trailer is locked, the driver's couple key can neither couple nor uncouple it: for a delivery that must keep its trailer, or a rental. Couple and Uncouple from a script still work. Returns false when the entity is not a vehicle. (server only) */
	setCouplingLocked(vehicle: Entity, locked: boolean): boolean;
	/** Set the fuel, clamped to 0..MaxFuel. Fires Vehicles.FuelChanged, and Vehicles.FuelEmpty if it reaches 0. (server only) */
	setFuel(vehicle: Entity, fuel: number): void;
	/** Set how much fuel the car burns each second while it is driven and moving, from 0 up. 0 means it never runs dry. (server only) */
	setFuelConsumption(vehicle: Entity, perSecond: number): void;
	/** Give the car a fuel tank (true) or take it away (false). Off for every car until you turn it on. With fuel on, the car burns FuelConsumption units a second while someone drives it and it is moving, and with none left it cannot accelerate (it rolls to a stop). It starts full (MaxFuel, 100 unless you change it). On an electric car the tank is its battery: it drains by the power the motor gives (a full battery of GetBatteryCapacity kWh is MaxFuel), comes back by regenerative braking as it slows with the throttle up, and Refuel charges it. (server only) */
	setFuelEnabled(vehicle: Entity, enabled: boolean): void;
	/** Color the car's headlights: color is "#RRGGBB", for the beams and a little in the lens. Nil gives the car's own headlights back. Every player sees the change. Returns false when the entity is not a car. (server only) */
	setHeadlightColor(vehicle: Entity, color?: string | undefined): boolean;
	/** Set the car's health, clamped to 0..MaxHealth. Lowering it counts as damage (Vehicles.Damaged fires, and Vehicles.Destroyed if it reaches 0). (server only) */
	setHealth(vehicle: Entity, health: number): void;
	/** Give the car health (true) or take it away again (false). It is off for every car until you turn it on, so a car you never touch crashes as it always did. With health on, crashes wear the car down (a hard enough crash wrecks it in one hit), and at 0 health the car is destroyed: it cannot accelerate until you Repair it. It starts full (MaxHealth, 100 unless you change it). (server only) */
	setHealthEnabled(vehicle: Entity, enabled: boolean): void;
	/** Fit the car's engine with a turbo or a supercharger, or take it out, at runtime: "turbo", "supercharger" or "none". For an upgrade shop in a racing game. A car built with a turbo or supercharger runs at its own max boost; on one built without, a fitted turbo makes 10 psi (full boost from 40% of the car's max rpm, spooling up in about 0.8 s) and a fitted supercharger 8 psi, as bolt-on kits do. Each change starts the max boost over at the new one's, so tune it after with SetMaxBoostPressure. "none" leaves the engine without boost: a car built with a turbo then makes what its engine does unboosted. The boost eases over in about 0.3 s, so a swap at speed doesn't jolt the car. Returns true when the car now has it; false, and nothing changes, for a vehicle that can't have one (an electric car, a bicycle, anything but a car with an engine). Errors for any other string. Example, a tuning shop's turbo kit: if Vehicles:GetInduction(car) == "none" and Vehicles:SetInduction(car, "turbo") then Vehicles:SetMaxBoostPressure(car, 12) end (server only) */
	setInduction(vehicle: Entity, induction: string): boolean;
	/** Run a car's lights from a script. light is "head" (the headlights and their beams), "rear" (the tail and brake lights), "reverse", "left", "right", "signals" (both sides: the hazards) or "all". mode is "on", "off" or "auto". On and off are the script's word and are final: the J key, night, braking, reverse and the driver's signal keys cannot change that light until you set it back to "auto" (a signal held on blinks). Auto gives the light back to the game: the headlights follow the J key and come on at night, the rear lights dim with the headlights and brighten when the car brakes, the reverse lights come on in reverse, and the signals follow the driver's [ and ] keys. The setting stays when the driver gets out. Returns false when the entity is not a car; errors on a light or mode it does not know. (server only) */
	setLights(vehicle: Entity, light: string, mode: string): boolean;
	/** Put one of the car's liveries on it: index counts from 0 in the liveries its vehicle was published with, and -1 takes the livery off. Every player sees the change. Returns false when the entity is not a car or the car has no livery at that index (the built-in cars have none). (server only) */
	setLivery(vehicle: Entity, index: number): boolean;
	/** Lock the differentials of the car the local player drives, as the K key does: "off", "rear", "front" or "frontAndRear" (only the ones the car can lock count). Locking works at 16 km/h or less and, in a car with a low range, only in low range; returns false, and nothing changes, otherwise. "off" always works. Errors on any other string. (client only) */
	setLocalAxleLock(lock: string): boolean;
	/** Shift the car the local player drives to gear (0 neutral, 1 and up forward), as the shift keys do: for a place's own shift buttons or shifter. Works only while the player shifts by hand (IsLocalManual). Returns false, and nothing changes, when they don't, the gear is not one the car has, or the car is going too fast for it (the engine would pass its rev limit). Reverse is not a gear to ask for: holding the brake at a stop reverses, as in an automatic car. Errors if gear is not a whole number. (client only) */
	setLocalGear(gear: number): boolean;
	/** Put the car the local player drives into low range (true) or out of it (false), as the G key does: for a place's own 4x4 switch. Returns false, and nothing changes, when the car has no low range or is moving faster than 5 km/h. Taking it out unlocks the differentials. (client only) */
	setLocalLowRange(on: boolean): boolean;
	/** Drive the tank or bulldozer the local player is driving with your own controls (two levers, a dual stick, on-screen buttons): left and right are the two tracks, each from -1 (full backward) to 1 (full forward); a number past either end is held to it. The vehicle goes forward by the average of the two and turns by half their difference, so (1, 1) drives straight, (1, -1) turns it right on the spot, and pulling both back brakes, then reverses once stopped, as the keys do. It is sent to the server like the keys, so every player sees the same drive. It lasts until you call it again: send new numbers whenever your controls change. If one of the two is nil it counts as 0; SetLocalTrackInput(nil, nil) hands the vehicle back to the keys. Returns false, and changes nothing, while the local player is not driving a tracked vehicle (check with Vehicles:GetLocalTrackSpeed, which is nil then). (client only) */
	setLocalTrackInput(left?: number | undefined, right?: number | undefined): boolean;
	/** Let drivers shift gears by hand (true, the default) or keep cars automatic (false), so everyone drives on the same footing. With a vehicle it is that car's rule; left out, it is the place's rule for every car, now and later. A car allows manual shifting only when both say so. A driver shifting by hand when it is turned off is put back on automatic at once. Each player still picks manual or automatic for themselves in Settings > Controls where it is allowed. Returns false when the entity is not a vehicle. (server only) */
	setManualShiftingAllowed(allowed: boolean, vehicle?: Entity | undefined): boolean;
	/** Set the most boost the car can store, from 1 to 1,000,000. (server only) */
	setMaxBoost(vehicle: Entity, max: number): void;
	/** Change the most boost the car's turbo or supercharger makes, in psi, held to 0..40: for a tuning shop. The car's torque curve is its engine at its own max boost, so more than that adds power, less takes it away, and 0 leaves the engine without boost. Returns false, and nothing changes, for a car without a turbo or supercharger (GetInduction is "none"). Example: a "Stage 2" tune, Vehicles:SetMaxBoostPressure(car, Vehicles:GetMaxBoostPressure(car) + 5) (server only) */
	setMaxBoostPressure(vehicle: Entity, psi: number): boolean;
	/** Set the tank's size, from 1 to 1,000,000. Lowering it below the fuel lowers the fuel too; raising it does not fill the tank. (server only) */
	setMaxFuel(vehicle: Entity, max: number): void;
	/** Set the most health the car can have, from 1 to 1,000,000. Lowering it below the car's health lowers the health too; raising it does not heal. (server only) */
	setMaxHealth(vehicle: Entity, max: number): void;
	/** Paint the car: color is "#RRGGBB", the same format as Backpack:SetWeaponColor. Returns false when the entity is not a car. (server only) */
	setPaintColor(vehicle: Entity, color: string): boolean;
	/** Give one layer of the car's paint a finish: layer is "primary", "secondary", "wheels", "interior" or "dashboard", and finish is "gloss", "metallic", "pearl", "matte", "satin", "metal", "chrome", "trim", "carbon", "brushed", "sandblast", "anodized", "leather", "perforated", "suede", "fabric", "woven", "carpet", "plastic_smooth", "plastic_grain", "plastic_soft", "wood" or "soft_rubber". Chrome ignores the layer's color. Every player sees the change. Returns false when the entity is not a car or the car has no paint on that layer. (server only) */
	setPaintFinish(vehicle: Entity, layer: string, finish: string): boolean;
	/** Color one layer of the car's paint: layer is "primary" (the body, as SetPaintColor), "secondary", "pearl", "wheels", "interior" or "dashboard", and color is "#RRGGBB". The pearl is the color the body paint shifts toward at glancing angles; it shows with the "pearl" finish (SetPaintFinish). Every player sees the change. Returns false when the entity is not a car or the car has no paint on that layer (see HasPaintLayer). (server only) */
	setPaintLayerColor(vehicle: Entity, layer: string, color: string): boolean;
	/** Put a look from GetPaintLook on the car: each layer in the table gets its color and finish, and pearl sets the pearl color. A layer the car does not have is skipped, so a look saved from one car still fits another; a missing key leaves that part as it is. Returns true when the car had paint to change, false when it is not a car or has none. A color that is not "#RRGGBB", a finish that is not one of the finish names or an unknown key is an error. (server only) */
	setPaintLook(vehicle: Entity, look: { primary?: { color: string; finish: string } | undefined; secondary?: { color: string; finish: string } | undefined; wheels?: { color: string; finish: string } | undefined; interior?: { color: string; finish: string } | undefined; dashboard?: { color: string; finish: string } | undefined; pearl?: string | undefined }): boolean;
	/** Give one layer of the car's paint a named look (see GetPaintPresets): its color, its finish and, for a pearl look on the body, its pearl color. Every player sees the change. Returns false when the entity is not a car, the car has no paint on that layer, or the name is not a look for that layer; an unknown name is not an error, so ask GetPaintPresets first. (server only) */
	setPaintPreset(vehicle: Entity, layer: string, preset: string): boolean;
	/** Open or shut one of the car's parts: part is "driverDoor", "passengerDoor", "rearLeftDoor", "rearRightDoor", "hood" or "trunk". Without a player the part swings there by itself (a remote, a script's own timing). With a player, their character walks round the car to the part's stand spot (GetPartStandSpot), faces it and lifts or pushes it with their hands, the part moving with them; that works for the trunk, the hood and the rear doors, and passing a player for a front door is an error (a front door swings as someone gets in or out, and shuts behind them). If the walk cannot be made or is cut short (the player is too far to walk there, is blocked, or walks off), the part still opens or shuts, by itself. Either way it stays, and every player sees it, also one who joins later. The newest call for a part wins: shutting it while a player is still on the way to open it stops them. Returns false when the entity is not a car, the car does not have that part (see GetOpenableParts), or the player is not on foot and alive; returns true at once, with nobody walking, when the part is already open or shut as asked. Example: Interaction.Interacted:Connect(function(car, player, part) if part == "hood" or part == "trunk" then Vehicles:SetPartOpen(car, part, not Vehicles:IsPartOpen(car, part), player) end end) (server only) */
	setPartOpen(vehicle: Entity, part: string, open: boolean, player?: Player | undefined): boolean;
	/** Set how hard an electric car slows itself when its driver lets off the throttle, in g, from 0 (it coasts) to 0.3 (close to one-pedal driving). The energy goes back into its battery. Returns false, and changes nothing, on a combustion car. Example: a "Chill" mode button: Vehicles:SetRegenBraking(car, 0.1) (server only) */
	setRegenBraking(vehicle: Entity, g: number): boolean;
	/** Let drivers repaint their car with the paint key (true, the default) or keep the colors you gave it (false). With a vehicle it is that car's rule; left out, it is the place's rule for every car, now and later. A driver may repaint only when both say so. Scripts can still paint any car. Returns false when the entity is not a vehicle. (server only) */
	setRepaintAllowed(allowed: boolean, vehicle?: Entity | undefined): boolean;
	/** Set the power the rider of a pedalled vehicle (a bicycle) keeps up at full effort, in watts, from 50 (a gentle ride) to 600 (a racer); a number outside that is held to it, and 0 gives the vehicle's own back. A stronger rider climbs faster and reaches a higher top speed. It stays with the vehicle, whoever rides it. Returns false when the vehicle is not pedalled. A negative number is an error. (server only) */
	setRiderPowerLimit(vehicle: Entity, watts: number): boolean;
	/** How much a hovercraft's skirt holds its line in turns, as a scale on its own: 1 is the hovercraft as it was built, 0 lets it slide like a real hovercraft on ice, and up to 5 grips almost like a car (for an arcade level or a power-up). Clamped to 0..5; it stays until you set it again, and a new vehicle starts at 1. Returns false, and changes nothing, for anything but a hovercraft. (server only) */
	setSlideAssist(vehicle: Entity, scale: number): boolean;
	/** Set how much sprint the rider of a pedalled vehicle (a bicycle) has left, from 0 to 100 (percent of a full reserve); a number outside that is held to it. 100 fills it, as an energy drink would; 0 empties it, and the rider cannot sprint again until it has filled back to 10. Returns false when the vehicle is not pedalled or has no sprint. (server only) */
	setSprintReserve(vehicle: Entity, percent: number): boolean;
	/** Neon underglow: color is "#RRGGBB", a glowing strip under the car and a soft glow on the ground beneath it (no real light, so it costs almost nothing). Nil turns it off. Every player sees the change. Returns false when the entity is not a car. (server only) */
	setUnderglow(vehicle: Entity, color?: string | undefined): boolean;
	/** Put the wheels called name on the car (see GetWheelOptions); "stock" takes the car's own wheels back. Every player sees the change, and the wheel wears the car's wheels paint color and finish. Looks only: driving does not change. Returns false when the entity is not a car, the car cannot swap, or name is not one of its options. (server only) */
	setWheels(vehicle: Entity, name: string): boolean;
	/** Tint the car's windows: level is 0 (none, the glass the car was published with), 1 (light), 2 (dark), 3 (limo) or 4 (pure black). Every player sees the change. Returns false when the entity is not a car (a car with no glass shows nothing). (server only) */
	setWindowTint(vehicle: Entity, level: number): boolean;
	/** Spawn a car at position and return it as an Entity. item is the library item id of a vehicle this place stores: the string Storage:Get returns for one of the place's storage names. Any other value errors -- an asset id, an object path, a built-in car's name, an item the place does not store, or a weapon. The car is a real replicated vehicle: every player sees it, walks up to it and can drive it. Read its Position, tag it, or Destroy it like any entity. The server builds cars one per frame, so the Entity comes back at once but the car is not ready to use: connect to Vehicles.Ready, which fires with the car when it is built, before you Seat, paint or Lock it or touch its health, fuel or boost (those error until then). (server only) */
	spawn(item: string, position: Vector3): Entity;
	/** Uncouple the trailer the vehicle tows or, given a trailer, uncouple it from what tows it. It works while moving and on a locked coupling. Returns false when nothing is coupled or the entity is not a vehicle. Fires Vehicles.Uncoupled with the reason "script". (server only) */
	uncouple(vehicle: Entity): boolean;
	/** Unlock the car, so anyone can open it again. A locked car opens only for the last player who drove it: anyone else's vehicle key rattles the door, and holding the key breaks in -- the window on that side breaks, the car unlocks, and it must be hotwired before it starts. The lock stays when the driver gets out, and its driver can also lock and unlock it from the seat (L / D-pad left). Returns false when the entity is not a car. (server only) */
	unlock(vehicle: Entity): boolean;
}
const Vehicles: VehiclesService;

/** Control who hears whom on voice chat, and see who is speaking. */
interface VoiceService {
	/** A player started talking on voice chat. Fires on the server (from the player's own report) and on clients (for players they can hear). Players with voice switched off never fire it.  Example: Voice.SpeakingStarted:Connect(function(p) print(p.Name .. " is talking") end) */
	readonly speakingStarted: Signal<[player: Player]>;
	/** A player stopped talking on voice chat. Fires wherever SpeakingStarted does. */
	readonly speakingStopped: Signal<[player: Player]>;
	/** Whether your rules let the listener hear the speaker. It does not know the players' own mutes and blocks, so a true here can still be silent for that listener. From 1.113 it is false for two players in different dimensions (Player.Dimension): they never hear each other, whatever the rules say. (server only) */
	canHear(listener: Player, speaker: Player): boolean;
	/** Whether you have muted this player for everyone with Voice:SetMuted. It says nothing about players' own mutes, and it is false while you have only muted them for some listeners. (server only) */
	isMuted(player: Player): boolean;
	/** Whether the player is talking on voice chat right now. Each player's game tells the server whether they are talking (a yes or no, never audio), so it can lag by a fraction of a second, and a modified game could lie: use it for indicators and game play, not for anything that must be secure. A muted player still counts as speaking. On a client it covers the players this player can hear, themselves included. Example: if Voice:IsSpeaking(p) then ShowMicIcon(p) end */
	isSpeaking(player: Player): boolean;
	/** Stop (true) or allow (false) one listener hearing one speaker; everyone else still hears the speaker. Use it for rules that depend on who is listening. Returns false when either player is not verified yet, or you already hold 4096 of these pairs. Lasts until either player leaves, or Voice:Reset. Example: for _, other in Players:GetPlayers() do Voice:MuteFor(other, dead, true) end -- the living cannot hear a dead player, who still hears them. (server only) */
	muteFor(listener: Player, speaker: Player, muted: boolean): boolean;
	/** Clear voice rules: every one that names player (muted, muted for someone, heard by an audience, or in one), or every rule on the server when you leave player out. (server only) */
	reset(player?: Player | undefined): void;
	/** Make a speaker heard only by the players in listeners (and by themselves); leave listeners out, or pass nil, to let everyone hear them again. This is team voice: set each player's audience to their team. At most 128 listeners. Returns false when the speaker is not verified yet or the list is too long. Lasts until the speaker leaves, or Voice:Reset. Mutes still apply on top. Example: Voice:SetAudience(p, Teams:GetPlayers(p.Team)) -- p's team hears p; call it again when teams change. (server only) */
	setAudience(speaker: Player, listeners?: (Player)[] | undefined): boolean;
	/** Mute (true) or unmute (false) a player's voice for everyone: nobody hears them until you unmute them, though they can still talk. Use it for players who are dead, jailed or out of the round. Returns false when the player is not verified yet (moments after joining). The mute lasts until the player leaves. It only ever makes them quieter: a player who has muted or blocked someone themselves keeps them muted whatever you do. Voice goes straight between players' games, not through the server, so the server cannot hear or record it, and each listener's game applies the mute. A player running a modified game could ignore it, so use it to run a game, never to protect a secret. Example: Players:OnPlayer(function(p) Voice:SetMuted(p, true) end) -- everyone starts muted until a round begins, then Voice:SetMuted(p, false) for the players in it. (server only) */
	setMuted(player: Player, muted: boolean): boolean;
}
const Voice: VoiceService;

/** Find and watch the things in the level. */
interface WorldService {
	/** The place's gravity in centimeters per second squared, pulling down: the place's settings.gravity (980, Earth, unless the place file sets another) until a script changes it. It moves everything: players, physics props, ragdolls, vehicles and projectiles. Player.GravityScale multiplies it for one player. Setting it (server only) clamps to 0..10000 (0 floats), reaches every client, players who join later included, and lasts for the rest of the session. Example: World.Gravity = 162 for the Moon. */
	gravity: number;
	/** Client only. An entity came into range of this player's machine: a piece of a large place's scenery was built near the player, or something a server script made in an area near the player was sent. Fires once each time, for an entity that has a tag or that a script made (a plain piece of scenery has neither, so a place with a million of them does not drown a handler; tag the ones you care about on the server). A physics entity fires it when its body is sent to this player (the player came near it), and EntityLeftRange when it stops being sent. An entity marked AlwaysRelevant is always in range: a piece of a place's scenery fires nothing when it is built or taken down; one a script made fires once, when it is first made on this machine. (client only) */
	readonly entityEnteredRange: Signal<[entity: Entity]>;
	/** Client only. An entity (one that has a tag or that a script made) went out of range of this player's machine: the player moved away from it. Its handle is still valid in the handler, but the entity may be gone from this machine for good (a clone is taken down; a piece of scenery is taken down and built again when the player returns). (client only) */
	readonly entityLeftRange: Signal<[entity: Entity]>;
	/** Sweep a box of this size (its full width, depth and height, at most 100 m on any side, kept square to the world's axes) from origin along direction and return the first thing it touches, in the same table as World:Raycast, or nil. Takes the same params as World:Raycast, and reaches scenery as far as it does on a player's machine (about 256 m). */
	blockcast(origin: Vector3, size: Vector3, direction: Vector3, params?: { maxDistance?: number | undefined; include?: (Entity | Player)[] | undefined; exclude?: (Entity | Player)[] | undefined; tag?: string | undefined; ignorePlayers?: boolean | undefined; layers?: (string)[] | undefined; excludeLayers?: (string)[] | undefined; dimension?: number | undefined }): { entity: Entity; player?: Player | undefined; position: Vector3; normal: Vector3; distance: number } | undefined;
	/** Like World:Blockcast, but returns every entity and player character the box touches along the whole path, nearest first, in the same list as World:RaycastAll. Takes the same params as World:RaycastAll. */
	blockcastAll(origin: Vector3, size: Vector3, direction: Vector3, params?: { maxDistance?: number | undefined; include?: (Entity | Player)[] | undefined; exclude?: (Entity | Player)[] | undefined; tag?: string | undefined; ignorePlayers?: boolean | undefined; layers?: (string)[] | undefined; excludeLayers?: (string)[] | undefined; maxResults?: number | undefined; dimension?: number | undefined }): ({ entity: Entity; player?: Player | undefined; position: Vector3; normal: Vector3; distance: number })[];
	/** Sweep an upright capsule (a player's shape) from origin along direction and return the first thing it touches, in the same table as World:Raycast, or nil. origin is the capsule's center; radius is at most 50 m; height is its full height, end caps included, at least twice the radius and at most 100 m. Distance is how far the center traveled. Takes the same params as World:Raycast, and reaches scenery as far as it does on a player's machine (about 256 m). Example: World:Capsulecast(pos, 35, 180, Vector3.new(0, 0, -500)) finds the ground under a player-sized shape. */
	capsulecast(origin: Vector3, radius: number, height: number, direction: Vector3, params?: { maxDistance?: number | undefined; include?: (Entity | Player)[] | undefined; exclude?: (Entity | Player)[] | undefined; tag?: string | undefined; ignorePlayers?: boolean | undefined; layers?: (string)[] | undefined; excludeLayers?: (string)[] | undefined; dimension?: number | undefined }): { entity: Entity; player?: Player | undefined; position: Vector3; normal: Vector3; distance: number } | undefined;
	/** Like World:Capsulecast, but returns every entity and player character the capsule touches along the whole path, nearest first, in the same list as World:RaycastAll. Takes the same params as World:RaycastAll. */
	capsulecastAll(origin: Vector3, radius: number, height: number, direction: Vector3, params?: { maxDistance?: number | undefined; include?: (Entity | Player)[] | undefined; exclude?: (Entity | Player)[] | undefined; tag?: string | undefined; ignorePlayers?: boolean | undefined; layers?: (string)[] | undefined; excludeLayers?: (string)[] | undefined; maxResults?: number | undefined; dimension?: number | undefined }): ({ entity: Entity; player?: Player | undefined; position: Vector3; normal: Vector3; distance: number })[];
	/** Put text in the world that every player sees, players who join later included, and return it as an Entity: a shop sign, a label over an objective, a scoreboard line. Server only. props: Text (the words, at most 512 characters; "\n" starts a new line), Size (letter height in cm, 30 by default, 1 to 2000), Color ("#RRGGBB", white by default), FaceCamera (turn to face each player's camera, off by default) and Rotation (which way it faces when FaceCamera is off, degrees as (pitch, yaw, roll): the text reads from its +X side). It is centered on position. Change it later with WorldText, WorldTextColor, WorldTextSize and FaceCamera, move it like any entity, and Destroy it to remove it. At most 256 exist at once in a place. Example: local sign = World:CreateText(Vector3.new(0, 0, 300), {Text = "Shop", Size = 60, FaceCamera = true}) (server only) */
	createText(position: Vector3, props?: { text?: string | undefined; size?: number | undefined; color?: string | undefined; faceCamera?: boolean | undefined; rotation?: Vector3 | undefined } | undefined): Entity;
	/** Every entity with this actor tag. */
	findByTag(tag: string): (Entity)[];
	/** The first entity whose name (actor label) matches, or nil. */
	findFirst(name: string): Entity | undefined;
	/** Every entity and player character touching a box of this size (its full width, depth and height, at most 100 m on any side, kept square to the world's axes) centered on center, nearest first. Takes the same params as World:GetEntitiesInRadius. */
	getEntitiesInBox(center: Vector3, size: Vector3, params?: { include?: (Entity | Player)[] | undefined; exclude?: (Entity | Player)[] | undefined; tag?: string | undefined; ignorePlayers?: boolean | undefined; maxResults?: number | undefined; layers?: (string)[] | undefined; excludeLayers?: (string)[] | undefined; dimension?: number | undefined }): (Entity)[];
	/** Every entity and player character touching a ball of this radius (at most 50 m) around center, nearest first. Overlap-only entities (triggers) count; entities with no collision never do. A character is listed as its Entity; Players:GetPlayerFromCharacter tells whose it is. params: Include, Exclude, Tag, IgnorePlayers, Layers, ExcludeLayers (collision layers, server scripts only), Dimension (1.113, server scripts only: only what belongs to that dimension, pieces at 0 too) and MaxResults (256 at most, and by default). Runs on this machine only; a script may make 256 spatial queries a frame. On a player's machine, the place's scenery counts only within about 256 m of the player; server scripts are unaffected. */
	getEntitiesInRadius(center: Vector3, radius: number, params?: { include?: (Entity | Player)[] | undefined; exclude?: (Entity | Player)[] | undefined; tag?: string | undefined; ignorePlayers?: boolean | undefined; maxResults?: number | undefined; layers?: (string)[] | undefined; excludeLayers?: (string)[] | undefined; dimension?: number | undefined }): (Entity)[];
	/** The place's block world, or nil when the place has none. A place may have two, one of each look: give "blocky" or "smooth" for that one; with no look, the place's first. */
	getVoxelWorld(look?: string | undefined): VoxelWorld | undefined;
	/** Call handler for every entity that has the tag now, and for each one that gets it later. */
	onTagged(tag: string, handler: (entity: Entity) => void): Connection;
	/** Call handler when an entity loses the tag. */
	onUntagged(tag: string, handler: (entity: Entity) => void): Connection;
	/** Cast a ray from origin along direction and return the first thing it hits: a table of Entity, Player, Position, Normal and Distance, or nil. Player is set when the hit is a player's character. The ray is as long as direction, or params.MaxDistance when given, and at most 1 km. It passes through overlap-only entities (triggers) and never hits entities with no collision. params: MaxDistance, Include (only these entities or players count), Exclude, Tag (only entities with this tag count), IgnorePlayers, Layers (only entities on these collision layers count; server scripts only), ExcludeLayers (look through entities on these layers) and Dimension (1.113, server scripts only: only what belongs to that dimension counts, the world's pieces at 0 too; see Player.Dimension). Runs on this machine only; a script may make 256 spatial queries a frame. On a player's machine, rays hit the place's scenery within about 256 m of the player (farther scenery is drawn but has no collision there); server scripts are unaffected. */
	raycast(origin: Vector3, direction: Vector3, params?: { maxDistance?: number | undefined; include?: (Entity | Player)[] | undefined; exclude?: (Entity | Player)[] | undefined; tag?: string | undefined; ignorePlayers?: boolean | undefined; layers?: (string)[] | undefined; excludeLayers?: (string)[] | undefined; dimension?: number | undefined }): { entity: Entity; player?: Player | undefined; position: Vector3; normal: Vector3; distance: number } | undefined;
	/** Like World:Raycast, but the ray goes on through what it hits and returns every entity and player character along it, nearest first, as a list of the same hit tables (empty when nothing is hit). Each entity is listed once, where the ray first meets it. Takes World:Raycast's params plus MaxResults (the most hits to return; 256 at most, and by default). Everything the ray passes through counts as one spatial query toward the 256 a script may make a frame. Example: World:RaycastAll(muzzle, aim * 3000, {MaxResults = 3}) returns up to three targets in a line. */
	raycastAll(origin: Vector3, direction: Vector3, params?: { maxDistance?: number | undefined; include?: (Entity | Player)[] | undefined; exclude?: (Entity | Player)[] | undefined; tag?: string | undefined; ignorePlayers?: boolean | undefined; layers?: (string)[] | undefined; excludeLayers?: (string)[] | undefined; maxResults?: number | undefined; dimension?: number | undefined }): ({ entity: Entity; player?: Player | undefined; position: Vector3; normal: Vector3; distance: number })[];
	/** Sweep a ball of this radius (at most 50 m) from origin along direction and return the first thing it touches, in the same table as World:Raycast, or nil. Distance is how far the ball's center traveled. Takes the same params as World:Raycast, and reaches scenery as far as it does on a player's machine (about 256 m). */
	spherecast(origin: Vector3, radius: number, direction: Vector3, params?: { maxDistance?: number | undefined; include?: (Entity | Player)[] | undefined; exclude?: (Entity | Player)[] | undefined; tag?: string | undefined; ignorePlayers?: boolean | undefined; layers?: (string)[] | undefined; excludeLayers?: (string)[] | undefined; dimension?: number | undefined }): { entity: Entity; player?: Player | undefined; position: Vector3; normal: Vector3; distance: number } | undefined;
	/** Like World:Spherecast, but returns every entity and player character the ball touches along the whole path, nearest first, in the same list as World:RaycastAll. Takes the same params as World:RaycastAll. */
	spherecastAll(origin: Vector3, radius: number, direction: Vector3, params?: { maxDistance?: number | undefined; include?: (Entity | Player)[] | undefined; exclude?: (Entity | Player)[] | undefined; tag?: string | undefined; ignorePlayers?: boolean | undefined; layers?: (string)[] | undefined; excludeLayers?: (string)[] | undefined; maxResults?: number | undefined; dimension?: number | undefined }): ({ entity: Entity; player?: Player | undefined; position: Vector3; normal: Vector3; distance: number })[];
}
const World: WorldService;

/** Items that lie in the world: dropped things, pickups, loot piles. A world item is a small server record, not an Entity, so thousands are affordable (a place holds 2,000). Nothing is on unless a script calls this service. */
interface WorldItemsService {
	/** The most world items a place holds: 2,000. Read only. */
	readonly limit: number;
	/** The local player's aim came onto a world item (it is the one the pickup prompt is about). For a script's own tooltip. (client only) */
	readonly selected: Signal<[item: WorldItem]>;
	/** The local player's aim left a world item. (client only) */
	readonly unselected: Signal<[item: WorldItem]>;
	/** Sets how an item lies in the world and is picked up. item is an id of lowercase letters, digits and _ (1 to 48 characters; an id may not start with _, which is reserved). Model is a StaticMesh of the place it lies as; without one it shows its Icon on a card. Pickup is "Key" (default, a tap of the Interact key), "Hold" (hold it for HoldSeconds, 0.5 by default, 0.1 to 5) or "Auto" (walk over it). Lifetime is how many seconds a player's drop of it lasts (600 by default, 0 = never). Name, Icon and MaxStack (1 by default, up to 9,999) are the item's name, picture and stack size; an item the place also defines with Items:Define takes them from there (what is given here for them is ignored) and this call gives the world-side settings only. An item that only Items:Define defines needs no call here at all: it lies as its Icon on a card until this gives it a Model. An item must be defined here or by Items:Define (or be a stored weapon from Storage:Get) before Spawn uses it. Defining an item again replaces its settings for items dropped afterwards. (server only) */
	define(item: string, options: { model?: string | undefined; pickup?: string | undefined; holdSeconds?: number | undefined; lifetime?: number | undefined; name?: string | undefined; icon?: string | undefined; maxStack?: number | undefined }): void;
	/** Drops count of an item as the player: 80 cm in front of them at chest height, tossed 300 cm/s forward and 150 cm/s up, lasting the item's Lifetime (600 s unless Define says otherwise). Owner is set to the player but locks nothing unless options give OwnerSeconds. Options are Spawn's. At most 10 drops a second per player; past that it errors. Inventory:Drop, the default inventory screen's Drop button and key, and the Drop-weapon key on an equipped inventory weapon call this, carrying the entry's Data, Loadout and uses left. (server only) */
	dropFromPlayer(player: Player, item: string, count: number, options?: { data?: Record<string, any> | undefined; loadout?: Record<string, any> | undefined; uses?: number | undefined; yaw?: number | undefined; lifetime?: number | undefined; owner?: Player | string | undefined; ownerTeam?: boolean | undefined; ownerSeconds?: number | undefined; merge?: boolean | undefined; save?: boolean | undefined; toss?: Vector3 | undefined } | undefined): WorldItem;
	/** The item with that id (WorldItem.Id), or nil. A client only knows the items near it. */
	get(id: string): WorldItem | undefined;
	/** How many world items the place holds. A client counts the ones near it. */
	getCount(): number;
	/** The world item an Item Spawn entity of the place holds right now, or nil while it is empty (waiting to refill, paused, or its item not defined yet). The Item Spawn is the place entity the level editor puts down; items it makes never time out and are not saved with the world. (server only) */
	getFromSpawn(spawn: Entity): WorldItem | undefined;
	/** The items within radius cm of center (at most 5,000 cm, 50 m; larger is cut to it), nearest first, 256 at most; item keeps only that item. A client sees only the items near it (within 150 m of the player), a server sees them all. */
	getInRadius(center: Vector3, radius: number, item?: string | undefined): (WorldItem)[];
	/** A player used a bag (the Interact key on it). Show your own menu with Contents and give what they choose with Bag:TakeStack(index, count). Not called for a player an owner lock keeps out. (server only) */
	onBagOpened(handler: (info: { player: Player; bag: WorldItem; contents: ({ item: string; count: number; data?: Record<string, any> | undefined; loadout?: Record<string, any> | undefined; uses?: number | undefined })[] }) => void): Connection;
	/** The saved world items are back (a place whose settings.worldItems.persistence is "server" saves them). Raised once, before players join, as Placing:OnPiecesLoaded is; Count is how many came back. (server only) */
	onLoaded(handler: (info: { count: number }) => void): Connection;
	/** A pickup landed. Item is the item id, Count how many were taken, Data and Loadout what the stack carried. (server only) */
	onPickedUp(handler: (info: { player: Player; item: string; count: number; data?: Record<string, any> | undefined; loadout?: Record<string, any> | undefined; uses?: number | undefined }) => void): Connection;
	/** Called on the spot before a pickup lands (the handler may not wait): a player is taking Count of Item. Return a number to take only that many (the rest stays), return false and a reason to refuse (the prompt shows the reason; Luau: return false, "Too heavy"; any language: return the reason text on its own), or return nothing to accept. Accepting runs the default pickup: a stored weapon (Storage:Get) is given to the Backpack with its usual rules; for any other item, a player who has an inventory that defines the item (Inventory:Start, Items:Define) gets it through Inventory:Add, with its Data, Loadout and uses left: what fits goes in, the rest stays on the ground with its count lowered, and the player sees "Inventory full". Otherwise (no inventory) a pickup a handler accepted removes what was taken from the world and OnPickedUp follows: your script gives the player the item; with no handler a non-weapon item is refused with "Nothing can carry this" and a warning in the log. OnPickedUp follows every pickup that landed. Not called for a player an owner lock keeps out. (server only) */
	onPickingUp(handler: (info: { player: Player; item: WorldItem; count: number }) => any): Connection;
	/** An item left the world. Reason is "picked", "expired", "cap", "merged" or "script". The handle still answers in the handler. (server only) */
	onRemoved(handler: (info: { item: WorldItem; reason: string }) => void): Connection;
	/** Pauses or resumes an Item Spawn entity. A paused spawn removes its item (OnRemoved with "script") and does not refill; resuming it refills at once. Errors for an entity that is not an Item Spawn. (server only) */
	setSpawnEnabled(spawn: Entity, enabled: boolean): void;
	/** Puts count of an item in the world at position. item must be defined by WorldItems:Define or be a stored weapon (Storage:Get; always one). Options: Data (a table carried with the stack), Loadout (a weapon's), Uses (a part-used consumable's uses left), Yaw, Lifetime (seconds it lasts; a script's spawn never times out unless you give one), Owner with OwnerSeconds (0 = no lock, the default; -1 = for good) and OwnerTeam, Merge (true by default; false for a display shelf), Save (true by default; false keeps the item out of the world save: use it for items your script spawns again at every start, or they pile up each restart) and Toss, a velocity in cm/s that makes it fly an arc and land. A resting item merges into the nearest like one within 150 cm. When the place already holds 2,000 the oldest item that has a timer is removed (OnRemoved with "cap"); if none has, Spawn errors. The result is the item, or the stack it merged into. (server only) */
	spawn(item: string, count: number, position: Vector3, options?: { data?: Record<string, any> | undefined; loadout?: Record<string, any> | undefined; uses?: number | undefined; yaw?: number | undefined; lifetime?: number | undefined; owner?: Player | string | undefined; ownerTeam?: boolean | undefined; ownerSeconds?: number | undefined; merge?: boolean | undefined; save?: boolean | undefined; toss?: Vector3 | undefined } | undefined): WorldItem;
	/** Puts a bag (a loot crate, a death bag) in the world: one world item that holds several stacks. contents is a list of {Item, Count, Data, Loadout, Uses} (what GetContents returns), at most 40 stacks (the bag has that many slots); every Item must be defined by WorldItems:Define (or be a stored weapon) and Count is 1 to its MaxStack. A player who uses the bag gets the inventory's container screen for it when they have an inventory (Inventory:Start; the bag is a box whose slots are its stacks, up to 40, with the same hooks and calls: Inventory:Transfer, OnMoving, GetEntries and Attach take the bag where they take an Entity), and OnBagOpened is raised too for a script that connects it (with no inventory it is the only way to open a bag): your script shows its menu and takes stacks with TakeStack. The bag lasts 600 seconds unless Lifetime says otherwise (0 = never) and removes itself when empty. Model is a StaticMesh of the place (the bag shows a plain card without one) and Name what its prompt calls it ("Bag"). Owner, OwnerTeam and OwnerSeconds lock it as for Spawn, and Save = false keeps it out of the world save (as for Spawn). A bag never merges. WorldItem.Item of a bag is "_bag". (server only) */
	spawnBag(position: Vector3, contents: ({ item: string; count: number; data?: Record<string, any> | undefined; loadout?: Record<string, any> | undefined; uses?: number | undefined })[], options?: { model?: string | undefined; name?: string | undefined; yaw?: number | undefined; lifetime?: number | undefined; owner?: Player | string | undefined; ownerTeam?: boolean | undefined; ownerSeconds?: number | undefined; save?: boolean | undefined; toss?: Vector3 | undefined } | undefined): WorldItem;
}
const WorldItems: WorldItemsService;

const task: {
	wait(seconds?: number): Promise<number>;
	spawn(fn: (...args: any[]) => any, ...args: any[]): void;
	delay(seconds: number, fn: (...args: any[]) => any, ...args: any[]): number;
	defer(fn: (...args: any[]) => any, ...args: any[]): number;
	cancel(id: number): void;
};

function setTimeout(fn: (...args: any[]) => void, ms?: number, ...args: any[]): number;
function setInterval(fn: (...args: any[]) => void, ms?: number, ...args: any[]): number;
function clearTimeout(id: number): void;
function clearInterval(id: number): void;

const console: {
	log(...args: any[]): void;
	info(...args: any[]): void;
	warn(...args: any[]): void;
	error(...args: any[]): void;
};

} // declare global
