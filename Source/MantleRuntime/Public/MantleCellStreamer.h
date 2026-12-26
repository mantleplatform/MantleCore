// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "MantleCellArea.h"
#include "MantleCellAssets.h"
#include "MantleCellLoader.h"
#include "MantleCellStreamPlan.h"
#include "MantleFarSetPlan.h"
#include "MantlePlaceBuilder.h"
#include "MantlePlaceCells.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class UWorld;

/** What the streamer has done and is doing, for the join screen, the logs and the measurements. */
struct MANTLERUNTIME_API FMantleCellStreamStats
{
	/** Cells now: waiting on a read, read and waiting for their assets, read and waiting for the builder, standing, being taken down, and ones that can never be read. */
	int32 CellsLoading = 0;
	int32 CellsAssetWait = 0;
	int32 CellsReady = 0;
	int32 CellsBuilt = 0;
	int32 CellsRemoving = 0;
	int32 CellsFailed = 0;

	/** Wanted cells (inside their draw distance of the view or its path) that do not stand yet: the backlog. */
	int32 CellsPending = 0;

	/** The nearest of them to the view, cm, with and without solid things in them; negative when nothing is pending. */
	double NearestPendingCm = -1.0;
	double NearestPendingSolidCm = -1.0;

	/** The nearest of them with solid things that is in front of the view (its nearest point is ahead of the view's velocity); negative when none is, or the view is not moving. */
	double NearestPendingAheadSolidCm = -1.0;

	/** Since the start: pieces built (one entity or one piece of a solid list), their instances and solid things, actors taken down, and cells built and released whole. */
	int64 UnitsBuilt = 0;
	int64 InstancesBuilt = 0;
	int64 SolidBuilt = 0;
	int64 ActorsRemoved = 0;
	int64 CellsBuiltEver = 0;
	int64 CellsReleasedEver = 0;
	int32 BuildErrors = 0;
	/** Plans made since the start (a Refresh that went through every cell's wants; one that was skipped because everything of ours already stands is not counted). */
	int32 PlansRun = 0;
	/** Later pieces of a long solid list that were skipped because a script destroyed the entity after its first piece was built. */
	int32 PiecesSkippedDestroyed = 0;
	/** Cells whose assets were asked for, and entities left out because their mesh could not be had (cells whose assets did not all arrive are built without them). */
	int64 CellAssetsAsked = 0;
	int64 EntitiesWithoutMesh = 0;
	int32 AssetsMissing = 0;
	/** Cells that gave up waiting for an asset (the timeout) and were built without it. */
	int32 AssetWaitTimeouts = 0;
	/** Longest a cell waited for its assets, seconds. */
	double LongestAssetWaitSeconds = 0.0;

	/** Game-thread seconds spent building and removing since the start, this tick's, and the worst tick's. */
	double BuildSeconds = 0.0;
	double RemoveSeconds = 0.0;
	double LastWorkSeconds = 0.0;
	double WorstWorkSeconds = 0.0;
	/** Ticks that took FMantleCellStreamSettings::SlowTickLogSeconds or more, each logged as one MANTLE_CELLS_SLOW_TICK line (see FMantleCellTickReport). */
	int64 SlowTicks = 0;
	/** Pieces that took 2, 5, 10 and 20 ms or more (each counted in every bucket it reaches). */
	int64 PiecesOver2Ms = 0;
	int64 PiecesOver5Ms = 0;
	int64 PiecesOver10Ms = 0;
	int64 PiecesOver20Ms = 0;
	/** The longest single piece, and its entity. */
	double LongestUnitSeconds = 0.0;
	FString LongestUnitEntity;

	/** The budget this tick was given, seconds. */
	double LastBudgetSeconds = 0.0;

	/**
	 * Far sets (stage 3a): twins made for cells (each time a cell is read for it), cells whose twin was built whole, twin entities and instances built, twin entities left out (their mesh failed,
	 * or an uploaded mesh had no Nanite data), twins now standing, handed-off entities (the real one stood: the twin was hidden), and the cell batches shown when a cell stopped being wanted.
	 */
	int64 FarSetsMade = 0;
	int64 FarSetsBuiltEver = 0;
	int64 FarEntitiesBuilt = 0;
	int64 FarInstancesBuilt = 0;
	int64 FarEntitiesLeftOut = 0;
	/** Twin entities left out or taken down because the entity was changed on this machine (see FMantleCellStreamer::FEntityChanged). */
	int64 FarEntitiesChanged = 0;
	/** The looks for changed entities: how many, their game-thread seconds in all, and the worst one. */
	int64 FarChangeScans = 0;
	double FarChangeScanSeconds = 0.0;
	double WorstFarChangeScanSeconds = 0.0;
	/** Twin entities left out for want of Nanite data, and how many of those (and of their instances) are see-through meshes (road paint, decals), which are published without it on purpose. */
	int64 FarLeftOutNoNanite = 0;
	int64 FarLeftOutSeeThrough = 0;
	int64 FarLeftOutSeeThroughInstances = 0;
	int32 FarSetsStanding = 0;
	int64 FarHandOffs = 0;
	int64 FarBatchesShown = 0;
	int64 FarBatchesHidden = 0;
	int64 FarSetsReleased = 0;
	/** Game-thread seconds the twins took: building, tearing down and showing and hiding. */
	double FarBuildSeconds = 0.0;
	double FarRemoveSeconds = 0.0;
	double FarToggleSeconds = 0.0;
	double WorstFarToggleSeconds = 0.0;
	double LongestFarUnitSeconds = 0.0;
	/** The audit (see FMantleFarAudit), summed over every run of it. */
	int64 FarAuditRuns = 0;
	int64 FarAuditDoubleDraws = 0;
	int64 FarAuditGaps = 0;

	/**
	 * The live budget (stage 8): the ladder now (1 = everything loads) and the lowest it has been, the pressure at the last look and the highest it has been (used / limit: over 1 is over budget), how many times
	 * it has been looked at, and what was counted at the last look: instances, solid things, far instances, Nanite root pages, and the process's memory share.
	 */
	double BudgetLadder = 1.0;
	double BudgetLowestLadder = 1.0;
	double BudgetPressure = 0.0;
	double BudgetWorstPressure = 0.0;
	int32 BudgetLooks = 0;
	int64 BudgetInstances = 0;
	int64 BudgetSolidThings = 0;
	int64 BudgetFarInstances = 0;
	int64 BudgetNaniteRootPages = 0;
	double BudgetMemoryShare = 0.0;
	int64 BudgetTextureBytes = 0;
	int64 BudgetMemoryBytes = 0;
	/** #189: how near full texture detail reaches now, cm, and the shortest it has been (FMantleBudgetTuning::TextureDetailMaxCm until textures are over at ladder 0). */
	double BudgetTextureDetailCm = 15000.0;
	double BudgetLowestTextureDetailCm = 15000.0;
	/** #189: the engine's pool for the streamed textures' top mips at the last look (FMantleStreamBudget::NextTexturePool); 0 when the streamer does not set it. */
	int64 BudgetTexturePoolBytes = 0;
	/** #189: the card at the last look, as the driver says (0 when unknown), and its pressure (FMantleStreamBudget::VideoPressure). */
	int64 BudgetVideoUsedBytes = 0;
	int64 BudgetVideoBudgetBytes = 0;
	double BudgetVideoPressure = 0.0;
	/** The View Distance setting's scale on the reach now (FMantleStreamBudget::ViewScale; 1 without Settings.ViewDistanceScale), and the textures' share of the card at the last look. */
	double ViewScale = 1.0;
	double BudgetTextureShare = 0.0;
	/** The player's raised ring now, cm (0 when the World load distance is Auto or no farther than the View Distance setting's ring). */
	double RaisedReachCm = 0.0;
};

/** What a whole-grid look at the twins found: each built twin entity is drawn exactly when it should be (FMantleFarSetPlan::ShouldShow), or its cell is being switched. */
struct FMantleFarAudit
{
	int32 Sets = 0;
	int32 Entities = 0;
	int32 Shown = 0;
	/** Drawn while its cell is near and the real entity stands: drawn twice. */
	int32 DoubleDraws = 0;
	/** Not drawn while it should be: nothing draws there. */
	int32 Gaps = 0;
	/** Neither, but still to be drawn or hidden: its cell's switch is under way (a few a tick). */
	int32 Switching = 0;
};

/**
 * Where one streamer tick's time went, phase by phase, and what each phase handled (step 1 of the big-map streaming plan: name the worst hitch before changing anything).
 * Filled on every tick with a clock read between phases; logged as one MANTLE_CELLS_SLOW_TICK line only when the tick took FMantleCellStreamSettings::SlowTickLogSeconds or more.
 */
struct MANTLERUNTIME_API FMantleCellTickReport
{
	/** The tick's phases, in the order the tick runs them. Remove, Build, FarBuild, FarRemove and WorkRest are the parts of the work step (RunWork). */
	enum EPhase : uint8
	{
		Pump,
		View,
		Progress,
		Refresh,
		TakeFinished,
		TakeAssets,
		TakeFarFinished,
		TakeFarAssets,
		AssetView,
		Remove,
		Build,
		FarBuild,
		FarRemove,
		WorkRest,
		Stats,
		Budget,
		Audit,
		Ground,
		Hold,
		PhaseCount
	};

	/**
	 * The parts of the phases that can be slow (step 1c: a run names what takes the time inside "refresh", "take", "remove" and "far remove"). Each is a clock around one piece of work and
	 * adds to PartSeconds. The parts of a phase are not all of it (the rest is the phase's own bookkeeping), and none lies inside another.
	 */
	enum EPart : uint8
	{
		PlanPath,        // refresh: the path the view and the extra views take
		PlanWaiting,     // refresh: cells loading, waiting for assets or ready that the path has left
		PlanStanding,    // refresh: standing cells that are released (handed to their take-down)
		PlanNear,        // refresh: the cells near the path (CellsNear)
		PlanPool,        // refresh: which are wanted, their rank, the sort
		PlanWants,       // refresh: the read-ahead list, cells dropped and added
		PlanFarWants,    // refresh: the far-only cells (CollectFarWants)
		PlanLoader,      // refresh: the loader told what is wanted (SetWanted)
		PlanPending,     // refresh: ranks of the cells waiting to be built
		FarScan,         // refresh: twins asked whether they changed on this machine
		FarVisibility,   // work: twins shown or hidden as their cell became near or not (SwitchFarSome)
		FarRelease,      // refresh: far sets let go or queued
		FarAcquire,      // refresh: far sets that ask for their assets
		TakeCell,        // take: a cell's file taken from the loader
		TakePrepare,     // take: its entities cut and filtered (PrepareCell, with the far set made)
		TakeAcquire,     // take: its assets asked for
		RemoveDestroy,   // remove: actors destroyed
		RemoveAssets,    // remove: a cell's assets given back
		FarRemoveDestroy, // far remove: twin actors destroyed
		FarRemoveAssets,  // far remove: a far set's assets given back
		PartCount
	};

	/** Seconds each part took in this tick. */
	double PartSeconds[PartCount] = {};
	/** The part's short name in the log line. */
	static const TCHAR* PartName(int32 Part);

	/** Seconds each phase took, and the whole tick (the phases plus what lies between them: Other). */
	double Seconds[PhaseCount] = {};
	double TotalSeconds = 0.0;
	/** The frame's DeltaSeconds as the tick was given it, and its work budget. */
	double DeltaSeconds = 0.0;
	double BudgetSeconds = 0.0;

	/** Refresh: plans made (0 or 1), cells near the path, cells wanted, cells handed to their take-down. */
	int32 Plans = 0;
	int32 PlanNearCells = 0;
	int32 PlanWantedCells = 0;
	int32 PlanReleasedCells = 0;
	/** TakeFinished: cells taken from the loader, the entities they held, and cells found unreadable. */
	int32 CellsTaken = 0;
	int32 CellEntitiesTaken = 0;
	int32 CellsFailed = 0;
	/** TakeFinished, frame marks only: each cell that asked for assets, with its entities and how many assets it started. */
	FString TakenAsks;
	/** TakeAssets and TakeFarAssets: cells (far sets) waiting for their assets as the phase began, and the ones that went on. */
	int32 AssetCellsWaiting = 0;
	int32 AssetCellsDone = 0;
	int32 FarAssetCellsWaiting = 0;
	int32 FarAssetCellsDone = 0;
	/** TakeFarFinished: far-only cells taken from the loader, and the entities they held. */
	int32 FarCellsTaken = 0;
	int32 FarCellEntitiesTaken = 0;
	/** Remove: actors destroyed and cells finished. Build: pieces, their instances, cells finished, and the longest piece. */
	int64 ActorsRemoved = 0;
	int64 CellsReleased = 0;
	int64 PiecesBuilt = 0;
	int64 InstancesBuilt = 0;
	int64 CellsBuilt = 0;
	double LongestPieceSeconds = 0.0;
	/** FarBuild: twin entities and their instances built, far sets finished. FarRemove: twin actors destroyed, far sets finished. */
	int64 TwinsBuilt = 0;
	int64 TwinInstancesBuilt = 0;
	int64 FarSetsBuilt = 0;
	int32 TwinsRemoved = 0;
	int64 FarSetsReleased = 0;
	/** Stats: wanted cells walked. Budget: looks taken (0 or 1). Audit: far sets audited (0 when it did not run). */
	int32 PendingCells = 0;
	int32 BudgetLooks = 0;
	int32 FarSetsAudited = 0;
	/** Ground: the own-ground question was asked (0 or 1). */
	int32 GroundLooks = 0;

	/** What stood at the end of the tick: whether a hold was on, the ladder, cells by state, far sets. */
	bool bHolding = false;
	double Ladder = 1.0;
	int32 CellsStanding = 0;
	int32 CellsReady = 0;
	int32 CellsAssetWait = 0;
	int32 CellsLoading = 0;
	int32 CellsRemoving = 0;
	int32 FarSets = 0;

	void Reset() { *this = FMantleCellTickReport(); }
	/** The phase's short name in the log line ("refresh", "build", ...). */
	static const TCHAR* PhaseName(int32 Phase);
	/** The tick's time not inside any phase: never below zero. */
	double OtherSeconds() const;
	/** The phase that took longest. */
	int32 SlowestPhase() const;
	/** The MANTLE_CELLS_SLOW_TICK line: the whole time, the slowest phase, every phase with its counts, and what stood. */
	FString ToLogLine() const;
};

/** Adds the time from its making to its end to one part of a tick's report (a scope around one piece of work). */
struct FMantleCellPartClock
{
	FMantleCellPartClock(FMantleCellTickReport& InReport, const FMantleCellTickReport::EPart InPart) : Report(InReport), Part(InPart), Start(FPlatformTime::Seconds()) {}
	~FMantleCellPartClock() { Report.PartSeconds[Part] += FPlatformTime::Seconds() - Start; }
	FMantleCellPartClock(const FMantleCellPartClock&) = delete;
	FMantleCellPartClock& operator=(const FMantleCellPartClock&) = delete;

private:
	FMantleCellTickReport& Report;
	const FMantleCellTickReport::EPart Part;
	const double Start;
};

/**
 * The actors the streamer holds now and their components (step 1 of the big-map streaming plan): the real cells' (standing ones apart from those being built or taken down) and the
 * far sets' twins. One walk over every actor: for the summary and the budget's ladder line, not every tick.
 */
struct MANTLERUNTIME_API FMantleCellActorCount
{
	int32 StandingCells = 0;
	int32 StandingActors = 0;
	int64 StandingComponents = 0;
	/** Cells being built or taken down, with an actor alive in them. */
	int32 OtherCells = 0;
	int32 OtherActors = 0;
	int64 OtherComponents = 0;
	/** Far sets with a twin actor alive. */
	int32 FarSets = 0;
	int32 FarActors = 0;
	int64 FarComponents = 0;
	/** How long the walk took. */
	double Seconds = 0.0;

	/** "actors 120 (components 240) in 30 standing cells, ..." for the log lines. */
	FString ToLogText() const;
};

/** Ground markers: what is known of one solid square that is not standing yet. */
struct MANTLERUNTIME_API FMantleGroundWatch
{
	/** When it was first inside the gate's reach, or negative. */
	double TouchedAt = -1.0;
	/** The player was put there (a hold), rather than travelling there. */
	bool bPlaced = false;
	bool bSaidNo = false;
	/** A closed gate named it: it is told when it stands, with or without -MantleFrameMarksAll. */
	bool bNamed = false;

	/** The reach touches it. */
	void Touch(double Now, bool bHolding);
	/** The reach moved off it before it stood: true when that has not been said yet. A later visit counts from its own start. */
	bool Leave();
};

/**
 * Builds a place's scenery cells around the player as they move and takes them down behind them (stage 2 of large places).
 *
 * The place's root (everything not in a cell) stands already. This keeps the cell index and reads the cell files of the cells that are wanted:
 * a cell is wanted when the view, or the path it is travelling (FMantleCellStreamPlan), is within the cell's drawDistance of its bounds. Wanted cells are read
 * (FMantleCellLoader's stream mode), then built a piece at a time within a per-frame time budget, nearest to the path first, solid things before
 * pictures. Each piece is one FMantlePlaceBuilder::Build of one entity (a long list of solid instances is cut into pieces first), so what the physics
 * solver first sees of it is final: static, in place. A built cell is taken down once the view is well past its drawDistance (the hysteresis in FMantleCellStreamSettings).
 *
 * The join and a teleport hold: BeginHold stays on until every cell around the view that wants to be built is, then OnHoldChanged(false), so the
 * owner can keep the player still meanwhile. A jump of the view (more than TeleportDistanceCm in a tick) begins one itself.
 *
 * Game thread. Driven by the engine's core ticker (like FMantlePlaceBuildRunner) unless bAutoTick is off. Log markers: MANTLE_CELLS_*.
 * Scenery only: cells hold StaticMesh and InstancedMesh entities with no parent, tags or script names (contract 5.2), so nothing a script can name is
 * ever missing because its cell is not built.
 */
class MANTLERUNTIME_API FMantleCellStreamer : public TSharedFromThis<FMantleCellStreamer>
{
public:
	UE_NONCOPYABLE(FMantleCellStreamer);

	/**
	 * Where the player is, when it is known yet (false: use the last place, or the start's). This is the view the join and a teleport hold for: its jumps
	 * are teleports, and the cells around it are what the hold waits for. It is the local character's place (or the camera's, when there is no character).
	 */
	using FViewProvider = TFunction<bool(FVector& OutLocation)>;

	/**
	 * Another place the scenery must stand around, which holds nothing: the camera when it is not at the player (a script can put it far from a
	 * character that still moves), and later whatever else the scenery must stand under. Key names the thing from tick to tick, so its velocity can be
	 * followed; a key that is not given one tick is forgotten.
	 */
	struct FExtraView
	{
		int32 Key = 0;
		FVector Location = FVector::ZeroVector;
	};
	using FExtraViewsProvider = TFunction<void(TArray<FExtraView>& OutViews)>;

	/** Called when the hold begins (true) and ends (false). */
	using FHoldChanged = TFunction<void(bool bHolding)>;

	/** Asked by the far sets: was this cell entity (by id) changed on this machine (destroyed, hidden, moved, given another look)? Such an entity has no far copy, and one that stands is taken down. */
	using FEntityChanged = TFunction<bool(const FString& EntityId)>;

	/** Moves whenever FEntityChanged's answers can have changed: the twins are asked about only when it has moved since they last were. Without it they are asked at every plan. */
	using FEntityChangeSerial = TFunction<uint64()>;

	/**
	 * A piece of a cell's entity stands: the entity's id (without the "~N" of a piece cut from a long list), its name and the actor. Called once for each piece, after it is
	 * built. The script world keeps a record of the entity while any piece of it stands.
	 */
	using FPieceBuilt = TFunction<void(const FString& EntityId, const FString& Name, AActor* Actor)>;

	/** A cell is being taken down: called once for each entity that had a piece standing in it, before its actors are destroyed. Also for every standing cell when the streamer stops. */
	using FEntityReleased = TFunction<void(const FString& EntityId)>;

	/**
	 * Starts streaming Root's cells into World. KnownIndex is the index when the caller has read it already. InitialView is where the view is until the
	 * provider has one. The streamer holds from the start (reason "join") until the area around the view stands.
	 */
	static TSharedRef<FMantleCellStreamer> Start(
		UWorld* World,
		const FMantlePlace& Root,
		const FMantleCellIndex* KnownIndex,
		const FMantleCellLoaderSettings& LoaderSettings,
		FViewProvider ViewProvider,
		const FVector& InitialView,
		const FMantleCellStreamSettings& Settings = FMantleCellStreamSettings());

	~FMantleCellStreamer();

	/** One engine tick of work. The core ticker calls it unless Settings.bAutoTick is off (tests tick by hand). */
	void Tick(double DeltaSeconds);

	/** Takes down every cell it built, and stops. Not needed when the world itself is going. */
	void Stop();

	/** One MANTLE_CELLS_SUMMARY line: what was built and taken down, the longest piece and the worst tick. Logged by Stop and when the world goes. */
	void LogSummary(const TCHAR* Why) const;

	void SetHoldChangedCallback(FHoldChanged InCallback) { HoldChanged = MoveTemp(InCallback); }

	/** The squares near a driving player (FMantleCellStreamPlan::NearPartOf): a player's collision streamer only, and only cells with solid things that can be read. */
	bool HasNearSquares() const { return Settings.Entities == EMantleCellEntities::CollisionOnly && !Settings.bKeepEveryCell; }
	/** Ground markers: how far the player's own body reaches from the view (cm), as the gate counts it. Without it, 0. */
	void SetBodyRadiusProvider(TFunction<double()> InProvider) { BodyRadiusProvider = MoveTemp(InProvider); }

	/** Ground markers: the gate closed on the player's own body; one MANTLE_GROUND_WAIT line says which squares of Query are not standing and why. */
	void LogGroundWait(const FMantleCellAreaQuery& Query, const FString& Body, double SpeedCmPerSecond);

	/** Who says whether an entity was changed here (see FEntityChanged). Without it no entity is. */
	void SetEntityChangedQuery(FEntityChanged InQuery) { EntityChanged = MoveTemp(InQuery); }
	void SetEntityChangeSerialQuery(FEntityChangeSerial InQuery) { EntityChangeSerial = MoveTemp(InQuery); }

	/** Who is told what stands (see FPieceBuilt, FEntityReleased). */
	void SetEntityCallbacks(FPieceBuilt InBuilt, FEntityReleased InReleased)
	{
		PieceBuilt = MoveTemp(InBuilt);
		EntityReleased = MoveTemp(InReleased);
	}

	/**
	 * Where the cells' meshes and materials come from. With it, a cell that has been read asks for its assets and is built when they have arrived (or failed:
	 * built without them) and gives them back when it comes down; without it (tests, a place whose assets are all prepared) a cell is built as soon as it is read.
	 */
	void SetCellAssets(TSharedPtr<IMantleCellAssets> InAssets) { CellAssets = MoveTemp(InAssets); }

	/** Holds until the cells around the view stand (or nothing has moved for HoldIdleTimeoutSeconds). A no-op when already holding. */
	void BeginHold(const TCHAR* Reason);
	bool IsHolding() const { return bHolding; }

	/**
	 * The join has gone on (the owner's Done ran). Until then every hold, the join's own and a teleport's (the server's character arriving somewhere other than the
	 * spot the join started at), waits for JoinHoldRadiusCm (600 m round the spot); from then on a hold waits for HoldRadiusCm.
	 */
	void NoteJoinDone();
	bool IsJoinPending() const { return bJoinPending; }

	/** How far from the view the hold waits for cells now: JoinHoldRadiusCm while the join is pending, else HoldRadiusCm. */
	double HoldRadiusNow() const { return bJoinPending ? Settings.JoinHoldRadiusCm : Settings.HoldRadiusCm; }

	/** What a hold waits for stands now: every cell for a streamer that keeps every cell, else the area HoldRadiusNow round the view. */
	bool IsHoldAreaBuilt() const;

	/**
	 * The join is pending, nothing holds, and the area round the view does not stand: the view moved after the join's hold ended (the server's character arrived less than a
	 * teleport from the spot the join was built for). The owner begins the join's hold again. False once a join hold has given up (nothing arriving), so it is not begun over and over.
	 */
	bool NeedsJoinHold() const { return bJoinPending && !bJoinHoldGaveUp && !bHolding && bIndexReady && !bStopped && !IsHoldAreaBuilt(); }

	/**
	 * Every cell that has a point within RadiusCm of Point and wants to be built from there (Point is within its drawDistance of it) stands, can
	 * never be read, or is not coming for now (FMantleCellLoader::IsCellDelayed). False until the index has been read.
	 */
	bool IsAreaBuilt(const FVector& Point, double RadiusCm) const;

	/** The cells IsAreaBuilt looks at, and how many of them stand, can never be read or are not coming for now (the join screen shows it). Zeros until the index has been read. */
	struct FAreaCount
	{
		int32 Cells = 0;
		int32 Done = 0;
	};
	FAreaCount CountArea(const FVector& Point, double RadiusCm) const;

	/** The hold's area as it is now (CountArea round the view, HoldRadiusNow; for a streamer that keeps every cell, every cell it builds). */
	FAreaCount CountHoldArea() const;

	/** Every cell this streamer builds stands, can never be read or is not coming for now (what the join of a streamer that keeps every cell waits for). False until the index has been read and planned. */
	bool IsEverythingBuilt() const;

	/**
	 * What the cells within Query.RadiusCm of Query.Point are doing: how many there are, how many stand (for a solid-only question, with something solid in them, whose
	 * solid pieces stand; their pictures may still be coming), which can never be read, and which are wanted and still on their way. Bodies that must not simulate
	 * without ground under them, and reflection probes that must not capture before their surroundings stand, ask this through FMantleCellArea.
	 */
	FMantleCellAreaState QueryArea(const FMantleCellAreaQuery& Query) const;

	/** Changes whenever the answer to a QueryArea can: a piece built, a cell standing, taken down or failed. Two reads that match mean nothing changed between them. */
	uint64 GetAreaSerial() const;

	/**
	 * Changes only when ground can go: a cell was handed to its take-down (its state is "taking down", which is not standing, from that moment, before its first piece goes)
	 * or failed. A body asks the area again at once when this changes, so it stops simulating in the frame its ground is released and not up to a tenth of a second later.
	 */
	uint64 GetTakeDownSerial() const { return TakeDownSerial + static_cast<uint64>(Stats.CellsFailed); }

	bool IsIndexReady() const { return bIndexReady; }
	bool HasFailed() const { return Loader.IsValid() && Loader->HasFailed(); }
	/** Only while IsIndexReady() (it is false again after Stop). */
	const FMantleCellIndex& GetIndex() const { checkf(bIndexReady && Loader.IsValid(), TEXT("GetIndex before the index is read, or after Stop")); return Loader->GetIndex(); }
	const FMantleCellStreamStats& GetStats() const { return Stats; }
	/** Where the last tick's time went (see FMantleCellTickReport): filled every tick, logged only for a slow one. */
	const FMantleCellTickReport& GetLastTickReport() const { return TickReport; }
	/** The actors held now and their components, real cells and far sets apart (see FMantleCellActorCount). Walks every actor. */
	FMantleCellActorCount CountActors() const;
	/** Cell files read since the start (the join screen counts each as progress). */
	int32 GetFilesRead() const { return Loader.IsValid() ? Loader->GetFilesReadTotal() : 0; }
	/** Cell files read plus pieces built: the join screen counts a change in it as progress. */
	int64 GetJoinWork() const { return Stats.UnitsBuilt + GetFilesRead(); }
	const FVector& GetViewLocation() const { return View.Location; }
	const FMantleCellView& GetView() const { return View; }
	const FMantleCellStreamSettings& GetSettings() const { return Settings; }

	/** This cell stands (every piece built). */
	bool IsCellBuilt(int32 CellIndex) const;

	/** Looks at every built twin entity and counts the ones drawn when they should not be (twice) and not drawn when they should be (see FMantleFarAudit). Logs the failures. */
	FMantleFarAudit AuditFarSets(const TCHAR* Why);

	/** What the cell's far set is doing, for tests and the logs: it exists, how many twin entities it has, how many are built, how many are drawn, whether its cell is wanted. */
	struct FFarSetView
	{
		bool bExists = false;
		int32 Entities = 0;
		int32 Built = 0;
		int32 Shown = 0;
		bool bWanted = false;
		int32 State = 0;
	};
	FFarSetView GetFarSetView(int32 CellIndex) const;

#if !UE_BUILD_SHIPPING
	/**
	 * Test tools, not in a shipped build: changes one number of the settings by name (lookahead seconds, budget and fastbudget in ms, readahead cells, release margin, skipbuild 0 or 1, keepall 0 or 1)
	 * so a run can compare two values in one launch. False for a name it does not know.
	 */
	bool SetTestSetting(const FString& Name, double Value);
#endif

	/** Where the streamer takes the view from once its owner can say (before that it is the initial view): a join sets this when the player is placed. */
	void SetViewProvider(FViewProvider InProvider) { ViewProvider = MoveTemp(InProvider); }

	/** The extra views (see FExtraView): what is wanted is every cell any of them, or the player, wants; none of them holds or teleports. */
	void SetExtraViewsProvider(FExtraViewsProvider InProvider) { ExtraViewsProvider = MoveTemp(InProvider); }

	/**
	 * One entity as a streamer with these Entities builds it, changed in place: PicturesNoCollision takes its collision off (false for a collision-only entity: nothing to draw);
	 * CollisionOnly makes a solid entity its collision alone, hidden in game, no shadow or materials, still blocking sight (false for one with no collision); the others leave it.
	 * True when the streamer builds it at all, before the SolidOnly/PicturesOnly split. Pure.
	 */
	static bool FitToEntities(FMantleEntity& Entity, EMantleCellEntities Entities);
	/** The streamer builds solid things (All, SolidOnly, CollisionOnly): it holds the player's own ground and answers solid area queries. */
	static bool BuildsSolids(EMantleCellEntities Entities);
	/** The streamer builds nothing but solid things (SolidOnly, CollisionOnly): a cell with none is nothing to it. */
	static bool BuildsOnlySolids(EMantleCellEntities Entities);

private:
	enum class ECellState : uint8 { Loading, Assets, Ready, Built, Removing };

	/** A cell that is not idle. */
	struct FCell
	{
		ECellState State = ECellState::Loading;
		/** Where it stands in the build order, as of the last plan. */
		FMantleCellStreamPlan::FRank Rank;
		/** Past the join's radius, asked for while the loading screen was up: its assets are asked for behind everything else. */
		bool bLater = false;
		bool bSolid = false;
		/** Ready: how many of Content's entities, from the front, are solid (they are built first): the cell's solid part stands once Cursor has passed them. */
		int32 SolidPieces = 0;

		/** Assets: when its assets were asked for, on the platform clock. */
		double AssetsAskedAt = 0.0;

		/** Ready: the entities not built yet, in build order (solid first); Cursor is the next. Pieces of a cut list are entities of their own. */
		FMantleCellContent Content;
		int32 Cursor = 0;

		/** Built and being built: the actors, for taking down; Removing: the ones left (RemoveCursor is the next). */
		TArray<TWeakObjectPtr<AActor>> Actors;
		int32 RemoveCursor = 0;

		/** The entities with a piece standing here (told to FPieceBuilt), each once, for FEntityReleased. */
		TArray<FString> EntityIds;

		/** The actor the first piece of each long list made (by the entity's id): the later pieces add their instances to its component. */
		TMap<FString, TWeakObjectPtr<AActor>> PieceActors;

		/** Ready: how many pieces of each entity (by base id) are still to be built here; the entity stands when the count reaches 0 (its far twin is then handed off). */
		TMap<FString, int32> PiecesLeft;
	};

	/** One entity of a cell's far set: the twin to build, and the actor once built. */
	struct FFarEntity
	{
		FMantleEntity Twin;
		FString BaseId;
		TWeakObjectPtr<AActor> Actor;
		/** What Actor draws: an InstancedMesh's instances, 1 for anything else. Kept here because Twin is handed to the builder. */
		int64 Instances = 0;
		bool bBuilt = false;
		/** The entity was changed on this machine: its far copy was taken down (or never built) and is not made again. */
		bool bDropped = false;
		/** The real entity is another streamer's (a standalone game's solid streamer keeps every solid thing built): it counts as standing whenever it is looked at. */
		bool bRealByOther = false;
	};

	enum class EFarState : uint8 { Idle, Assets, Ready, Built };

	/** A cell's far set. Made when the cell is read (by the real flow or for the far reach alone); built once the view is far enough from the cell to want it. */
	struct FFarSet
	{
		EFarState State = EFarState::Idle;
		TArray<FFarEntity> Entities;
		/** The entities as the asset set wants to see them (meshes and materials only), asked for under the far holder. */
		TArray<FMantleEntity> Needs;
		int32 Cursor = 0;
		double AssetsAskedAt = 0.0;
		bool bAssetsHeld = false;
		/** The cell is wanted by the real flow now (the view's path is within its drawDistance), as of the last plan. */
		bool bWanted = false;
		/** The cell is near enough for its real entities to draw it alone (FMantleFarSetPlan::IsNear): the twins of those that stand are hidden. */
		bool bNear = false;
		/** The set waits in FarSwitchCells: its twins from SwitchCursor on are still to be drawn or hidden as bNear says, a few a tick. */
		bool bSwitching = false;
		int32 SwitchCursor = 0;
		const TCHAR* SwitchWhy = TEXT("");
		int32 SwitchedOn = 0;
		int32 SwitchedOff = 0;
		int32 SwitchTicks = 0;
		double SwitchSeconds = 0.0;
		/** Base ids of this streamer's real entities that stand now. */
		TSet<FString> Standing;
		FMantleCellStreamPlan::FRank Rank;
		bool bDestroying = false;
		int32 DestroyCursor = 0;
		/** The set waits in FarAcquireCells to ask for its assets (a join's plan finds dozens at once; they are asked for a few a tick, the nearest first). */
		bool bAcquireQueued = false;
	};

	/** An extra view as tracked from tick to tick. */
	struct FTrackedView
	{
		FMantleCellView View;
		FVector LastSample = FVector::ZeroVector;
		FVector LastRefreshLocation = FVector::ZeroVector;
	};

	explicit FMantleCellStreamer(const FMantleCellStreamSettings& InSettings);

	void OnIndexReady();
	void SampleView(double DeltaSeconds);
	void SampleExtraViews(double DeltaSeconds);
	/** Where a cell stands in the build order: its best rank over the player and the extra views. */
	FMantleCellStreamPlan::FRank RankFor(int32 CellIndex) const;
	/** The fastest of the views, cm a second: what the budget follows. */
	double FastestViewSpeed() const;
	void Refresh();

	// ---- Ground markers (MantleCellStreamerGround.cpp): log lines only, nothing they keep changes what is streamed ----
	/** The collision streamer of a process that draws. */
	bool MarksGround() const;
	double GroundReachCm() const;
	static bool SquareStands(const FCell& Cell);
	void NoteGroundReach(const TArray<int32>& Candidates);
	void CheckGround();
	/** Cell is null for a square never asked for. bLeft: the reach moved off it before it stood. */
	void LogGroundReady(int32 CellIndex, const FCell* Cell, const FMantleGroundWatch& Watch, bool bStands, bool bLeft) const;
	/** A picture square's assets arrived. */
	void NotePictureReady(int32 CellIndex, double WaitedSeconds);
	TFunction<double()> BodyRadiusProvider;
	/** The body radius the near squares use: read once a Refresh, the provider looking the player up each time. */
	double NearBodyRadiusCm = 0.0;
	/** What SendNearCells sent last. A cell let go leaves them, so asking for it again is told again. */
	TArray<int32> SentNearFront;
	TArray<int32> SentNearNext;
	TMap<int32, FMantleGroundWatch> Ground;
	int64 PicturesReady = 0;
	int64 PicturesLate = 0;
	double PictureWaitSeconds = 0.0;
	double LongestPictureWaitSeconds = 0.0;

	void TakeFinishedCells();
	/** Cells waiting for their assets: those whose assets are in (or failed, or took too long) go on to the builder. */
	void TakeAssetCells();
	/** The cell's assets that could not be had are left out of what is built: entities whose mesh failed, a failed material's slot (the mesh's own is kept). Logged once per asset. */
	void LeaveOutMissing(int32 CellIndex, FCell& Cell, const TArray<FString>& Missing);
	/** Gives the cell's assets back. */
	void ReleaseAssets(int32 CellIndex);
	FMantleCellStreamPlan::ENearPart NearPartOf(int32 CellIndex) const;
	/** Ahead of the car or around it: wanted outside its draw distance too, and never let go. */
	bool IsHeldNear(int32 CellIndex) const;
	/** Tells the cell assets which squares' models go first, when that differs from what they were told. */
	void SendNearCells();
	void RunWork(double BudgetSeconds);
	bool RemoveSome(double Deadline);
	bool BuildOne();
	void PrepareCell(int32 CellIndex, FCell& Cell);
	void QueueRemoval(int32 CellIndex);
	/** Tells EntityReleased about every entity of the cell that has a piece standing. */
	void ReleaseEntities(FCell& Cell);
	void UpdateStats();

	// ---- Live budgets (MantleCellStreamerBudget.cpp) ----
	/** What the cells that stand or are being built hold now, against FMantleBudgetLimits' units. */
	FMantleBudgetUse MeasureBudgetUse() const;
	/** One cell's counts added to Use (what the budget counts a cell as). */
	void AddCellToUse(const FMantleCellInfo& Info, FMantleBudgetUse& Use) const;
	/** The count pressure Use would come to if the ladder were NextLadder: Use plus the cells and twins that reach would newly want. Once the process's memory is read (the counts that stand in for it no longer press), the memory is projected too: grown by the counts' largest growth (FMantleStreamBudget::ProjectedMemoryPressure); the higher of the two. */
	double ProjectedCountPressure(const FMantleBudgetLimits& Limits, const FMantleBudgetUse& Use, double NextLadder) const;
	/** Every Settings.BudgetTuning.StepSeconds (not while holding): looks at the pressure and moves the ladder; a move re-plans at once. */
	void UpdateBudget(double DeltaSeconds);
	/**
	 * Every tick: reads the View Distance setting's scale (Settings.ViewDistanceScale) and the player's World load distance (Settings.WorldLoadDistanceCm); a change sets the
	 * reach scales again, widens or narrows the cell search, re-plans at once and logs one line.
	 */
	void UpdateViewScale();
	/**
	 * Settings.ReachScale, Settings.FarSets.ReachScale and the raise (RingViewScale, RaisedReachCm, RaiseShare) from the ladder, the View Distance setting and the player's World
	 * load distance (FMantleStreamBudget::CellReachScale, FarReachScale, RaisedReachCm, RaiseShare): the one place they are set.
	 */
	void ApplyReachScales();
	/** LevelRadii: each level's widest drawDistance, or the raised ring where that is farther and the level holds ring cells (FMantleStreamBudget::RingFromCm). */
	void RefreshLevelRadii();

	// ---- Far sets (MantleCellStreamerFar.cpp) ----
	bool FarEnabled() const;
	/** Makes the cell's far set from the entities it holds (all of them, before the real flow cuts and filters them). A cell that has one already keeps it. */
	void MakeFarSet(int32 CellIndex, const TArray<FMantleEntity>& Source);
	/** After a plan: which cells' far sets are wanted by the real flow now (shows or hides their twins), which are let go, which are built next; Path is the plan's. */
	void RefreshFar(const FMantleCellStreamPlan::FPath& Path);
	/** The far-only cells to read, after the real flow's own; the ones the real flow wants itself are not read for the far set. */
	void CollectFarWants(const FMantleCellStreamPlan::FPath& Path, const TArray<int32>& RealWants, TArray<int32>& OutFarWants);
	/** Takes down the twin of every entity that was changed here since the last look, and leaves it out of the sets still to be built. */
	void DropChangedTwins();
	void TakeFinishedFarCells();
	void TakeFarAssetCells();
	bool BuildOneFar();
	bool AcquireFarSome(double Deadline);
	bool RemoveFarSome(double Deadline);
	/** A real entity (by base id) of the cell stands: its twin, if it is drawn, is hidden in the same step. */
	void OnRealEntityStanding(int32 CellIndex, const FString& BaseId);
	/** The cell's real entities are going: they no longer count as standing, so its twins are drawn. */
	void OnRealCellLeaving(int32 CellIndex);
	/** Has each built twin of the cell drawn or hidden as ShouldShow says, from the first on, by SwitchFarSome. */
	void QueueFarSwitch(int32 CellIndex, FFarSet& Set, const TCHAR* Why);
	/** Once a tick: draws and hides the queued cells' twins, no more than the settings' count (cells past their edge first); all of them during a hold. */
	void SwitchFarSome();
	void ReleaseFarAssets(int32 CellIndex, FFarSet& Set);
	void LogFarSummary(const TCHAR* Why) const;
	/** Notes progress for the holds and the asset waits: this streamer's own work every tick, the place's downloads (CellAssets->GetProgressMark) every ProgressSampleSeconds while something waits on them. */
	void SampleProgress(double DeltaSeconds);
	void CheckHold();
	/** Why a hold is not moving, in the log: the pending cells and the files they wait for. */
	void LogStall(double QuietSeconds) const;
	void SetHolding(bool bNow, const TCHAR* Reason);

	const FMantleCellInfo& InfoOf(int32 CellIndex) const { return Loader->GetIndex().Cells[CellIndex]; }

	FMantleCellStreamSettings Settings;
	TWeakObjectPtr<UWorld> World;
	TSharedPtr<FMantleCellLoader> Loader;
	TSharedPtr<IMantleCellAssets> CellAssets;
	/** Assets already named in the log as missing (once each). */
	TSet<FString> MissingAssetsLogged;
	FViewProvider ViewProvider;
	FExtraViewsProvider ExtraViewsProvider;
	TMap<int32, FTrackedView> ExtraViews;
	FHoldChanged HoldChanged;
	FEntityChanged EntityChanged;
	FEntityChangeSerial EntityChangeSerial;
	uint64 LastChangeSerial = 0;
	bool bChangeSerialKnown = false;
	FPieceBuilt PieceBuilt;
	FEntityReleased EntityReleased;
	/** The meshes this streamer has built a piece of (for the slow-piece log: is this the first time). */
	TSet<FString> MeshesBuilt;
	FTSTicker::FDelegateHandle TickerHandle;

	/** The root's place id (for the slice place the builder wants) and the builder's own place for one piece at a time. */
	FMantlePlace SlicePlace;
	FMantleBuildOptions SliceOptions;

	bool bIndexReady = false;
	/** The live budget's ladder (1 = everything loads, 0 = the least), and the time since it was last looked at. */
	double Ladder = 1.0;
	/** The View Distance setting's scale on the reach (FMantleStreamBudget::ViewScale), as UpdateViewScale last read it. */
	double ViewScale = 1.0;
	/** The player's World load distance, cm, as UpdateViewScale last read it (0 = Auto). */
	double WorldLoadDistanceCm = 0.0;
	/** The textures' share of the card at the last budget look (FMantleBudgetLimits::TextureShare); -1 before the first, so the first is logged. */
	double TextureShare = -1.0;
	double SecondsSinceBudgetLook = 0.0;
	/** Time since memory last lowered the ladder (a large number at the start, so the first look may). */
	double SecondsSinceMemoryLower = 1.0e9;
	/** #189: how near full texture detail reaches (below the ladder; FMantleBudgetTuning::TextureDetailMaxCm), and the time since it last moved. */
	double TextureDetailCm = 15000.0;
	double SecondsSinceTextureDetailMove = 1.0e9;
	/** #189: the engine's texture pool this streamer last set (FMantleCellStreamSettings::ApplyTexturePool); 0 before the first look. */
	int64 TexturePoolBytes = 0;
	TArray<double> LevelOverhangs;
	TArray<double> LevelRadii;

	/** Every cell that is not idle, by index position. */
	TMap<int32, FCell> Cells;
	/** The cells read and waiting to be built; cells loading, in the order handed to the loader; cells standing (for the release check). */
	TArray<int32> ReadyCells;
	/** Cells read and waiting for their assets. */
	TArray<int32> AssetCells;
	TArray<int32> LoadingCells;
	TArray<int32> BuiltCells;
	TArray<int32> RemovingCells;
	/** Wanted cells that do not stand, from the last Refresh (the backlog). */
	TArray<int32> PendingCells;

	/** Far sets by cell index (see FFarSet), and the far-only cells being read, waiting for assets, waiting to be built and being taken down. */
	TMap<int32, FFarSet> FarSets;
	TArray<int32> FarLoadingCells;
	TArray<int32> FarAssetCells;
	TArray<int32> FarReadyCells;
	TArray<int32> FarRemovingCells;
	/** Idle far sets that the plan found wanted and that ask for their assets one by one inside the work budget (AcquireFarSome). */
	TArray<int32> FarAcquireCells;
	/** The cells whose twins are being drawn or hidden, a few a tick (SwitchFarSome). */
	TArray<int32> FarSwitchCells;
	/** The last plan's path, for the far sets. */
	FMantleCellStreamPlan::FPath LastPath;
	double FarAuditSeconds = 0.0;
	/** Each level's far reach (the largest of its cells'), for finding the cells a far set may want. */
	TArray<double> FarLevelRadii;

	FMantleCellView View;
	FVector LastSample = FVector::ZeroVector;
	FVector LastRefreshLocation = FVector::ZeroVector;
	double SecondsSinceRefresh = 0.0;
	bool bHaveSample = false;
	bool bRefreshNeeded = true;
	/** A keep-every-cell streamer whose last plan left nothing to read, build or wait for: its wants never change after that (they do not depend on the view), so it plans no more. */
	bool bKeepAllSettled = false;

	bool bHolding = false;
	/** How far round the spot the join waits for this cell. The one place the join's list is chosen (stand-ins for far squares would be added to it here). */
	double JoinReachFor(const FMantleCellInfo& Info) const;

	/** Whether the join waits for this cell, seen from the view. */
	bool IsJoinCell(const FMantleCellInfo& Info) const;

	/** While the join holds: whether the squares past its radius may be asked for yet (every one of its own is asked for and nothing of them waits to start). */
	bool MayAskPastJoin(const TArray<int32>& Candidates) const;

	/** Whether the join still waits to learn where the player arrives (FMantleCellStreamSettings::JoinSpotKnown); the hold does not give up meanwhile. Every tick. */
	void UpdateJoinSpotWait();

	/** The character arrived far from the guess after the wait ran out: what the guess asked for and the join does not need is given back. */
	void DropStrayJoinCells();

	/** A square asked for "later" that is now one of the join's own, or ground near the player, comes forward. */
	void HastenNeededLater();

	/** The squares past the join's radius, for the log line when the join ends: asked for, given up before they were read, and brought forward. */
	int32 LaterAsked = 0;
	int32 LaterDropped = 0;
	int32 LaterHastened = 0;

	/** The join has not gone on yet (see NoteJoinDone): holds wait for JoinHoldRadiusCm. */
	bool bJoinPending = true;
	/** A hold gave up (nothing arriving) while the join was pending: NeedsJoinHold does not ask for another. */
	bool bJoinHoldGaveUp = false;
	bool bWaitingForJoinSpot = false;
	bool bJoinSpotWaitOver = false;
	bool bDropStrayJoinCells = false;
	/** The squares past the join's radius have been started (MayAskPastJoin said so once): they are not given up if a file of the join's turns up after. */
	bool bPastJoinOpen = false;
	double JoinSpotWaitStartSeconds = 0.0;
	/** The own-ground hold timed out with its cells still not standing: no new one starts until they do (a cell stuck on its assets must not freeze the player again every minute). */
	bool bOwnGroundGaveUp = false;
	/** The solid instances already counted into a frame's work (MANTLE_FRAME_SLOW). */
	int64 FrameSolidsSeen = 0;
	/** Progress (SampleProgress), on the platform clock: the last time anything moved, and the last time the place's downloads did; the marks they were last seen at. */
	double LastProgressSeconds = 0.0;
	double LastAssetProgressSeconds = 0.0;
	int64 LastOwnProgressMark = -1;
	int64 LastAssetProgressMark = 0;
	bool bAssetProgressMarkKnown = false;
	/** This quiet spell of a hold has been logged (LogStall). */
	bool bStallLogged = false;
	double SecondsSinceAssetSample = 0.0;
	/** Cells handed to QueueRemoval since the start (GetTakeDownSerial). */
	uint64 TakeDownSerial = 0;
	double HoldStartSeconds = 0.0;
	FString HoldReason;

	/** The loader is pumped from Tick (its settings did not give it a ticker of its own: tests). */
	bool bPumpLoader = false;

#if !UE_BUILD_SHIPPING
	/** Test tool: the cell's entities are read and counted but not built, so a run can tell what the reading costs in memory from what the building does. */
	bool bTestSkipBuild = false;
#endif

	bool bStopped = false;
	FMantleCellStreamStats Stats;
	/** This tick's (once it ends, the last tick's) phases and counts; the phases add their counts to it as they run. */
	FMantleCellTickReport TickReport;
};
