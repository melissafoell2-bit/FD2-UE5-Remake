#include "Fd2DosDatabase.h"
#include "Fd2DosEasyItems.h"

#include "Dom/JsonValue.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>

namespace
{
using FObject = TSharedPtr<FJsonObject>;
using FArray = TArray<TSharedPtr<FJsonValue>>;
const FArray EmptyArray;

std::string Utf8(const FString& Value) { return std::string(TCHAR_TO_UTF8(*Value)); }

struct FReader
{
    FString& Error;
    void Fail(const FString& Message) { if (Error.IsEmpty()) Error = Message; }
    const FArray& Array(const FObject& Object, const TCHAR* Key)
    {
        const FArray* Values = nullptr;
        if (!Object || !Object->TryGetArrayField(Key, Values))
        { Fail(FString::Printf(TEXT("Missing/invalid array: %s"), Key)); return EmptyArray; }
        return *Values;
    }
    FObject Object(const TSharedPtr<FJsonValue>& Value, const TCHAR* Context)
    {
        if (!Value || Value->Type != EJson::Object)
        { Fail(FString::Printf(TEXT("Expected object: %s"), Context)); return MakeShared<FJsonObject>(); }
        return Value->AsObject();
    }
    int Integer(const TSharedPtr<FJsonValue>& Value, const TCHAR* Context)
    {
        if (!Value || Value->Type != EJson::Number)
        { Fail(FString::Printf(TEXT("Expected integer: %s"), Context)); return 0; }
        const double Number = Value->AsNumber();
        if (!std::isfinite(Number) || std::floor(Number) != Number ||
            Number < std::numeric_limits<int>::min() || Number > std::numeric_limits<int>::max())
        { Fail(FString::Printf(TEXT("Integer out of range: %s"), Context)); return 0; }
        return static_cast<int>(Number);
    }
    int Int(const FObject& Object, const TCHAR* Key)
    { return Integer(Object ? Object->TryGetField(Key) : nullptr, Key); }
    int OptionalInt(const FObject& Object, const TCHAR* Key, int Missing)
    { return Object && Object->HasField(Key) ? Int(Object, Key) : Missing; }
    bool OptionalBool(const FObject& Object, const TCHAR* Key, bool Missing)
    {
        bool Value = Missing;
        if (Object && Object->HasField(Key) && !Object->TryGetBoolField(Key, Value))
            Fail(FString::Printf(TEXT("Expected boolean: %s"), Key));
        return Value;
    }
    FString String(const FObject& Object, const TCHAR* Key)
    {
        FString Value;
        if (!Object || !Object->TryGetStringField(Key, Value))
            Fail(FString::Printf(TEXT("Missing/invalid string: %s"), Key));
        return Value;
    }
    fd2::Cell Cell(const FObject& Object) { return {Int(Object, TEXT("x")), Int(Object, TEXT("y"))}; }
};

fd2::Camp SourceCamp(int Raw, FReader& Reader)
{
    switch (Raw)
    {
    case 0: return fd2::Camp::Enemy;
    case 1: return fd2::Camp::Npc;
    case 2: return fd2::Camp::Friend;
    default: Reader.Fail(TEXT("Unknown source camp (expected 0 enemy, 1 NPC, 2 friend)")); return fd2::Camp::Enemy;
    }
}

fd2::TargetKind Target(int Raw, bool Unused, FReader& Reader)
{
    if (Raw == 0) return fd2::TargetKind::Hostile;
    if (Raw == 1) return fd2::TargetKind::Friendly;
    if (Raw == 2) return fd2::TargetKind::NpcOnly;
    if (Raw == 3) return fd2::TargetKind::PlayerOnly;
    if (Unused) return fd2::TargetKind::Self;
    Reader.Fail(FString::Printf(TEXT("Unresolved active target code: %d"), Raw));
    return fd2::TargetKind::Self;
}

void Gap(fd2::Database& Database, const FString& Message)
{
    const auto Text = Utf8(Message);
    if (std::find(Database.unresolvedRules.begin(), Database.unresolvedRules.end(), Text) == Database.unresolvedRules.end())
        Database.unresolvedRules.push_back(Text);
}

template<std::size_t Rows, std::size_t Columns>
void Table(FReader& Reader, const FObject& Json, const TCHAR* Key, std::array<std::array<int, Columns>, Rows>& Out)
{
    const auto& RowsJson = Reader.Array(Json, Key);
    if (RowsJson.Num() != Rows) { Reader.Fail(FString::Printf(TEXT("Wrong row count: %s"), Key)); return; }
    for (int Row = 0; Row < RowsJson.Num(); ++Row)
    {
        if (RowsJson[Row]->Type != EJson::Array || RowsJson[Row]->AsArray().Num() != Columns)
        { Reader.Fail(FString::Printf(TEXT("Wrong table shape: %s"), Key)); return; }
        for (int Column = 0; Column < static_cast<int>(Columns); ++Column)
            Out[Row][Column] = Reader.Integer(RowsJson[Row]->AsArray()[Column], Key);
    }
}

template<std::size_t Count>
void Table(FReader& Reader, const FObject& Json, const TCHAR* Key, std::array<int, Count>& Out)
{
    const auto& Values = Reader.Array(Json, Key);
    if (Values.Num() != Count) { Reader.Fail(FString::Printf(TEXT("Wrong value count: %s"), Key)); return; }
    for (int Index = 0; Index < Values.Num(); ++Index) Out[Index] = Reader.Integer(Values[Index], Key);
}

std::uint64_t SpellBits(FReader& Reader, const FObject& Row)
{
    if (Row->HasField(TEXT("spells_raw")))
    {
        const auto& Bytes = Reader.Array(Row, TEXT("spells_raw"));
        if (Bytes.Num() != 4) { Reader.Fail(TEXT("Roster spells_raw must be exactly 4 source bytes")); return 0; }
        std::uint64_t Mask = 0;
        for (int I = 0; I < 4; ++I)
        {
            const int Byte = Reader.Integer(Bytes[I], TEXT("spells_raw"));
            if (Byte < 0 || Byte > 255) Reader.Fail(TEXT("spells_raw byte out of range"));
            Mask |= static_cast<std::uint64_t>(Byte & 255) << (I * 8);
        }
        return Mask;
    }
    double Value = 0;
    if (!Row->TryGetNumberField(TEXT("spells_mask"), Value) || Value < 0 || Value > 4294967295.0 || std::floor(Value) != Value)
    { Reader.Fail(TEXT("Party spells_mask must be an unsigned 32-bit source field")); return 0; }
    return static_cast<std::uint64_t>(Value);
}

void Inventory(FReader& Reader, const FArray& Raw, fd2::Unit& Unit, const fd2::Database& Database)
{
    if (Raw.Num() > 8) { Reader.Fail(TEXT("Original unit inventory exceeds 8 slots")); return; }
    bool Equipped[2] = {false, false};
    for (int I = 0; I < Raw.Num(); ++I)
    {
        const int ItemId = Reader.Integer(Raw[I], TEXT("inventory item"));
        if (ItemId == 255) continue;
        if (ItemId < 0 || ItemId >= static_cast<int>(Database.items.size()))
        { Reader.Fail(TEXT("Inventory references an unknown source item")); continue; }
        auto& Slot = Unit.inventory[I];
        Slot.item = fd2::ItemId(ItemId);
        Slot.flags = 0;
        const auto& Item = Database.items[ItemId];
        // Raw item IDs >=128 are the armor group, not an equipment flag.
        const int Group = ItemId >= 128 ? 1 : 0;
        if (Item.type <= 31 && !Equipped[Group])
        {
            Slot.flags |= 0x40;
            Equipped[Group] = true;
            Unit.attack += Item.attack; Unit.defense += Item.defense;
            Unit.hit += Item.hit; Unit.evade += Item.evade;
        }
    }
}

fd2::Growth Growth(FReader& Reader, const FObject& Row, const FArray& Learning)
{
    fd2::Growth Result;
    auto Range = [&](const TCHAR* Key, fd2::GrowthRange& Out)
    {
        const auto& Pair = Reader.Array(Row, Key);
        if (Pair.Num() != 2) { Reader.Fail(TEXT("Growth must contain exactly two source bounds")); return; }
        Out.minimum = Reader.Integer(Pair[0], Key);
        Out.maximumExclusive = Reader.Integer(Pair[1], Key);
        if (Out.maximumExclusive < Out.minimum) Reader.Fail(TEXT("Growth range reversed"));
    };
    Range(TEXT("ap"), Result.attack); Range(TEXT("dp"), Result.defense);
    Range(TEXT("dx"), Result.dexterity); Range(TEXT("hp"), Result.hp); Range(TEXT("mp"), Result.mp);
    const int Learn = Reader.Int(Row, TEXT("learn_index"));
    if (Learn >= 0)
    {
        if (Learn >= Learning.Num()) { Reader.Fail(TEXT("Learning table index out of bounds")); return Result; }
        const auto& Entries = Reader.Array(Reader.Object(Learning[Learn], TEXT("learning")), TEXT("entries"));
        for (const auto& Entry : Entries)
        {
            if (Entry->Type != EJson::Array || Entry->AsArray().Num() != 2)
            { Reader.Fail(TEXT("Learning entry must have level and spell ID")); continue; }
            Result.learning.emplace_back(Reader.Integer(Entry->AsArray()[0], TEXT("learning level")),
                fd2::SpellId(Reader.Integer(Entry->AsArray()[1], TEXT("learning spell"))));
        }
    }
    return Result;
}

fd2::Unit MakeUnit(FReader& Reader, const FObject& Seed, const FObject& Roster,
                   const FArray& GrowthRows, const FArray& Learning, const fd2::Database& Database)
{
    fd2::Unit Unit;
    const int Portrait = Roster ? Reader.Int(Roster, TEXT("portrait")) : Reader.Int(Seed, TEXT("portrait"));
    Unit.character = fd2::CharacterId(Portrait);
    Unit.form = fd2::ResourceIndex(Portrait);
    // E398 and E9ED initially write the same identity to +7 and +8. Later
    // transformations may change +7 while +8 remains the original identity.
    Unit.sourceIdentityByte8 = Portrait;
    Unit.level = Reader.Int(Roster ? Roster : Seed, TEXT("level"));
    Unit.job = Reader.Int(Seed, TEXT("job_code")); Unit.race = Reader.Int(Seed, TEXT("race_code"));
    Unit.move = Reader.Int(Seed, TEXT("move"));
    if (Portrait < 68)
    {
        if (Portrait < 0 || Portrait >= GrowthRows.Num()) { Reader.Fail(TEXT("Character growth row unavailable")); return Unit; }
        Unit.growth = Growth(Reader, Reader.Object(GrowthRows[Portrait], TEXT("growth")), Learning);
        // E9ED:EB21..EB6A and E398:E5B1..E601 add the original named
        // template's words18/20/22 before storing the low16 stat fields.
        Unit.baseAttack = static_cast<std::uint16_t>(Reader.Int(Seed, TEXT("base_attack")) + Unit.growth.attack.minimum * Unit.level);
        Unit.baseDefense = static_cast<std::uint16_t>(Reader.Int(Seed, TEXT("base_defense")) + Unit.growth.defense.minimum * Unit.level);
        Unit.baseDexterity = static_cast<std::uint16_t>(Reader.Int(Seed, TEXT("base_speed")) + Unit.growth.dexterity.minimum * Unit.level);
        Unit.maxHp = Reader.Int(Seed, TEXT("base_hp")) + (Unit.level - 1) * Unit.growth.hp.minimum;
        Unit.maxMp = Reader.Int(Seed, TEXT("base_mp")) + (Unit.level - 1) * Unit.growth.mp.minimum;
        Unit.expPerLevel = Reader.OptionalInt(Seed, TEXT("exp_per_level"), 30);
    }
    else
    {
        Unit.baseAttack = Reader.Int(Seed, TEXT("ap_per_level")) * Unit.level;
        Unit.baseDefense = Reader.Int(Seed, TEXT("dp_per_level")) * Unit.level;
        Unit.baseDexterity = Reader.Int(Seed, TEXT("dx_per_level")) * Unit.level;
        Unit.maxHp = Reader.Int(Seed, TEXT("hp_per_level")) * Unit.level;
        Unit.maxMp = Reader.Int(Seed, TEXT("mp_per_level")) * Unit.level;
        Unit.expPerLevel = Reader.Int(Seed, TEXT("exp_per_level"));
    }
    Unit.hp = Unit.maxHp; Unit.mp = Unit.maxMp;
    Unit.attack = Unit.baseAttack; Unit.defense = Unit.baseDefense;
    Unit.hit = Unit.baseDexterity; Unit.evade = Unit.baseDexterity;
    Unit.spellMask = SpellBits(Reader, Roster ? Roster : Seed);
    Inventory(Reader, Reader.Array(Roster ? Roster : Seed, Roster ? TEXT("items") : TEXT("equipment_raw")), Unit, Database);
    if (Roster)
    {
        Unit.camp = SourceCamp(Reader.Int(Roster, TEXT("camp")), Reader);
        Unit.sourceRecord = fd2::RosterRecordIndex(Reader.Int(Roster, TEXT("roster_record_index")));
        const auto& Behaviour = Reader.Array(Roster, TEXT("behavior_raw"));
        if (Behaviour.Num() != 2) Reader.Fail(TEXT("Roster behavior_raw requires two bytes"));
        else Unit.aiMode = Reader.Integer(Behaviour[0], TEXT("AI behavior")) & 15;
        const int Kind = Reader.Int(Roster, TEXT("drop_kind"));
        const int Value = Reader.Int(Roster, TEXT("drop_value"));
        if (Kind == 0 && Value >= 0 && Value < static_cast<int>(Database.items.size())) Unit.dropItem = fd2::ItemId(Value);
        else if (Kind == 1) Unit.dropGold = Value;
        else if (Kind == 2) Unit.deathEvent = Value;
        // Kind 3 is a chapter-banner dispatch, not a D handler; preserved in JSON.
    }
    return Unit;
}
}

bool FFd2DosDatabase::Build(const TSharedPtr<FJsonObject>& Json, fd2::Database& Out, FString& Error)
{
    Error.Reset();
    FReader Reader{Error};
    fd2::Database Database;
    if (!Json) { Error = TEXT("DOS database JSON is null"); return false; }
    if (Reader.Int(Json, TEXT("schema_version")) != 1) Reader.Fail(TEXT("Unsupported DOS database schema"));
    Database.sourceVariant = Utf8(Reader.String(Json, TEXT("source_variant")));
    const auto& Items = Reader.Array(Json, TEXT("items"));
    for (int I = 0; I < Items.Num(); ++I)
    {
        const auto Row = Reader.Object(Items[I], TEXT("item"));
        fd2::Item Item;
        const int Id = Reader.Int(Row, TEXT("id"));
        if (Id != I) Reader.Fail(TEXT("Items must retain source table order"));
        Item.id = fd2::ItemId(Id); Item.type = Reader.Int(Row, TEXT("type_code"));
        Item.attack = Reader.Int(Row, TEXT("attack")); Item.defense = Reader.Int(Row, TEXT("defense"));
        Item.hit = Reader.Int(Row, TEXT("hit_rate")); Item.evade = Reader.Int(Row, TEXT("ev_bonus"));
        Item.special = Reader.Int(Row, TEXT("special")); Item.specialChance = Reader.Int(Row, TEXT("special_chance"));
        Item.rangeMin = Reader.Int(Row, TEXT("range_min")); Item.rangeMax = Reader.Int(Row, TEXT("range_max"));
        Item.effectKind = Reader.Int(Row, TEXT("effect_kind")); Item.effectAmount = Reader.Int(Row, TEXT("effect_amount"));
        const int DistanceRaw = Reader.Int(Row, TEXT("use_distance"));
        Item.useDistance = DistanceRaw & 15; Item.useLine = (DistanceRaw & 16) != 0;
        Item.useArea = Reader.Int(Row, TEXT("use_area"));
        Item.target = Target(Reader.Int(Row, TEXT("use_target")), Item.effectKind == 0, Reader);
        Item.price = Reader.Int(Row, TEXT("price")); Item.consumable = Item.type == 32;
        Database.items.push_back(std::move(Item));
    }
    for (const auto& Value : Reader.Array(Json, TEXT("spells")))
    {
        const auto Row = Reader.Object(Value, TEXT("spell"));
        fd2::Spell Spell;
        Spell.id = fd2::SpellId(Reader.Int(Row, TEXT("id")));
        Spell.damage = Reader.Int(Row, TEXT("damage")); Spell.hitRate = Reader.Int(Row, TEXT("hit_rate"));
        Spell.distance = Reader.Int(Row, TEXT("distance")); Spell.area = Reader.Int(Row, TEXT("area"));
        Spell.mpCost = Reader.Int(Row, TEXT("mp_cost")); Spell.line = Reader.OptionalBool(Row, TEXT("is_line"), false);
        Spell.reserved = Reader.OptionalBool(Row, TEXT("reserved"), false);
        Spell.target = Target(Reader.Int(Row, TEXT("target_code")), Spell.reserved, Reader);
        Database.spells.push_back(std::move(Spell));
    }
    if (Database.items.size() != 215 || Database.spells.size() != 36) Reader.Fail(TEXT("Selected DOS variant requires 215 items and 36 spell records"));
    Table(Reader, Json, TEXT("move_costs"), Database.moveCosts);
    Table(Reader, Json, TEXT("equip_types"), Database.equipTypes);
    Table(Reader, Json, TEXT("resistance"), Database.magicResistance);
    Table(Reader, Json, TEXT("critical"), Database.criticalPercent);
    std::array<int, 6> TerrainAttack{}, TerrainDefense{};
    Table(Reader, Json, TEXT("terrain_ap_pct"), TerrainAttack);
    Table(Reader, Json, TEXT("terrain_dp_pct"), TerrainDefense);
    for (int Terrain = 0; Terrain < 6; ++Terrain)
        if (fd2::TerrainAttack(100, Terrain) != 100 + TerrainAttack[Terrain] ||
            fd2::TerrainDefense(100, Terrain) != 100 + TerrainDefense[Terrain])
            Reader.Fail(TEXT("Core terrain percentages do not match the selected DOS EXE"));

    std::map<int, FObject> MapSources;
    for (const auto& Value : Reader.Array(Json, TEXT("maps")))
    {
        const auto Row = Reader.Object(Value, TEXT("map"));
        fd2::Map Map;
        Map.id = fd2::MapId(Reader.Int(Row, TEXT("id")));
        if (MapSources.contains(Map.id.value)) Reader.Fail(TEXT("Duplicate source map ID"));
        MapSources[Map.id.value] = Row;
        Map.width = Reader.Int(Row, TEXT("width")); Map.height = Reader.Int(Row, TEXT("height"));
        for(const auto& Start:Reader.Array(Row,TEXT("player_starts")))
            Map.sourcePlayerStarts.push_back(Reader.Cell(Reader.Object(Start,TEXT("source party start"))));
        if(Map.sourcePlayerStarts.size()!=static_cast<size_t>(Reader.Int(Row,TEXT("max_party"))))
            Reader.Fail(TEXT("Original field player-position count differs from max_party"));
        if (Map.width <= 0 || Map.height <= 0 || Map.width > 512 || Map.height > 512)
        { Reader.Fail(TEXT("Map dimensions out of bounds")); continue; }
        const auto& Terrain = Reader.Array(Row, TEXT("terrain"));
        if (Terrain.Num() != Map.height) Reader.Fail(TEXT("Map terrain height mismatch"));
        for (const auto& Line : Terrain)
        {
            if (Line->Type != EJson::Array || Line->AsArray().Num() != Map.width)
            { Reader.Fail(TEXT("Map terrain must be nested rows matching its own width")); continue; }
            for (const auto& Cell : Line->AsArray())
            {
                const int Type = Reader.Integer(Cell, TEXT("terrain movement type"));
                if (Type < 0 || Type > 5) Reader.Fail(TEXT("Terrain movement type outside source domain"));
                Map.terrain.push_back(static_cast<std::uint8_t>(Type));
            }
        }
        Map.tileEvents.assign(Map.width * Map.height, -1);
        const auto& Tiles = Reader.Array(Row, TEXT("tiles"));
        const auto& CellIds = Reader.Array(Row, TEXT("cell_ids"));
        const auto& Controls = Reader.Array(Row, TEXT("shape_controls"));
        const auto& Chests = Reader.Array(Row, TEXT("treasures"));
        const auto& Bindings = Reader.Array(Row, TEXT("reserved_slots"));
        if (Tiles.Num() != Map.height || CellIds.Num() != Map.height || Chests.Num() != 16 || Bindings.Num() != 16)
        { Reader.Fail(TEXT("Map source planes or control tables have invalid shape")); continue; }
        for (int Y = 0; Y < Map.height; ++Y)
        {
            if (Tiles[Y]->Type != EJson::Array || CellIds[Y]->Type != EJson::Array ||
                Tiles[Y]->AsArray().Num() != Map.width || CellIds[Y]->AsArray().Num() != Map.width)
            { Reader.Fail(TEXT("Map tile/event plane row width mismatch")); continue; }
            for (int X = 0; X < Map.width; ++X)
            {
                const int Tile = Reader.Integer(Tiles[Y]->AsArray()[X], TEXT("tile index")) & 0x3ff;
                const int Plane = Reader.Integer(CellIds[Y]->AsArray()[X], TEXT("cell plane")) & 31;
                if (!Controls.IsValidIndex(Tile)) { Reader.Fail(TEXT("Missing tile control row")); continue; }
                const int Flags = Reader.Int(Reader.Object(Controls[Tile], TEXT("shape control")), TEXT("flags"));
                if ((Flags & 0x60) != 0 && Chests.IsValidIndex(Plane))
                {
                    const auto Chest = Reader.Object(Chests[Plane], TEXT("treasure descriptor"));
                    const int Kind = Reader.Int(Chest, TEXT("kind")); const int Content = Reader.Int(Chest, TEXT("content"));
                    if ((Kind == 0 && Content == 0) || (Kind == 1 && Content == 0)) continue;
                    fd2::Treasure Treasure; Treasure.sourceIndex = Plane; Treasure.cell = {X, Y};
                    if (Kind == 0) Treasure.item = fd2::ItemId(Content);
                    else if (Kind == 1) Treasure.gold = Content;
                    else { Gap(Database, FString::Printf(TEXT("map %d chest %d: kind %d requires original handler semantics"), Map.id.value, Plane, Kind)); continue; }
                    Map.treasures.push_back(std::move(Treasure));
                }
                else if ((Flags & 0x60) == 0 && Plane > 0 && Plane <= 16)
                {
                    const int Binding = Reader.Integer(Bindings[Plane - 1], TEXT("cell binding"));
                    const int EventId = Binding & 255, Mode = (Binding >> 8) & 255;
                    if (EventId == 255) continue;
                    if (Mode == 1) Map.tileEvents[Y * Map.width + X] = EventId;
                    else Gap(Database, FString::Printf(TEXT("map %d D%d: cursor mode %d dispatch belongs to input presenter"), Map.id.value, EventId, Mode));
                }
            }
        }
        Database.maps.push_back(std::move(Map));
    }
    if (Database.maps.size() != 33) Reader.Fail(TEXT("Selected DOS source requires all 33 maps"));

    const auto& Party = Reader.Array(Json, TEXT("party"));
    const auto& Enemies = Reader.Array(Json, TEXT("enemies"));
    const auto& GrowthRows = Reader.Array(Json, TEXT("growth"));
    const auto& Learning = Reader.Array(Json, TEXT("learning"));
    auto Seed = [&](int Portrait) -> FObject
    {
        const auto& Rows = Portrait < 68 ? Party : Enemies;
        const int Index = Portrait < 68 ? Portrait : Portrait - 68;
        if (!Rows.IsValidIndex(Index)) { Reader.Fail(TEXT("Unit source template unavailable; refusing invented stats")); return MakeShared<FJsonObject>(); }
        return Reader.Object(Rows[Index], TEXT("unit template"));
    };
    if (Json->HasField(TEXT("initial_party_ids")))
        for (const auto& Value : Reader.Array(Json, TEXT("initial_party_ids")))
            Database.initialParty.push_back(MakeUnit(Reader, Seed(Reader.Integer(Value, TEXT("initial party ID"))), nullptr, GrowthRows, Learning, Database));
    else Gap(Database, TEXT("Initial party append order has not been bound from DOS B0"));
    if (Json->HasField(TEXT("initial_gold"))) Database.initialGold = Reader.Int(Json, TEXT("initial_gold"));
    else Gap(Database, TEXT("Initial gold has not been bound from DOS new-game initialization"));

    const FArray* ChapterRows = nullptr;
    if (!Json->TryGetArrayField(TEXT("chapters"), ChapterRows))
        Reader.Fail(TEXT("DOS chapter dispatch metadata is not yet compiled; refusing inferred transitions"));
    else for (const auto& Value : *ChapterRows)
    {
        const auto Row = Reader.Object(Value, TEXT("chapter"));
        fd2::Chapter Chapter;
        Chapter.id = fd2::ChapterId(Reader.Int(Row, TEXT("id")));
        Chapter.map = fd2::MapId(Reader.Int(Row, TEXT("map_id")));
        Chapter.next = fd2::ChapterId(Reader.OptionalInt(Row, TEXT("next_chapter"), -1));
        Chapter.victoryWhenEnemiesGone = Reader.OptionalBool(Row, TEXT("victory_when_enemies_gone"), false);
        if (!MapSources.contains(Chapter.map.value)) { Reader.Fail(TEXT("Chapter references an absent map")); continue; }
        const auto Map = MapSources.at(Chapter.map.value);
        for (const auto& Start : Reader.Array(Map, TEXT("player_starts"))) Chapter.playerStarts.push_back(Reader.Cell(Reader.Object(Start, TEXT("party start"))));
        std::set<int> InitialGroups;
        if (Row->HasField(TEXT("initial_groups")))
            for (const auto& Group : Reader.Array(Row, TEXT("initial_groups"))) InitialGroups.insert(Reader.Integer(Group, TEXT("initial activation group")));
        else Gap(Database, FString::Printf(TEXT("chapter %d initial activation groups not source-bound"), Chapter.id.value));
        const auto& Roster = Reader.Array(Map, TEXT("roster"));
        const auto& Starts = Reader.Array(Map, TEXT("unit_starts"));
        const int Regular = Reader.Int(Map, TEXT("n_regular"));
        for (const auto& Entry : Roster)
        {
            const auto Record = Reader.Object(Entry, TEXT("roster"));
            const int SourceIndex = Reader.Int(Record, TEXT("roster_record_index"));
            const int Group = Reader.Int(Record, TEXT("activation_group_raw"));
            if (!InitialGroups.contains(Group))
                Gap(Database, FString::Printf(TEXT("chapter %d group %d: staged spawn awaits source event binding"), Chapter.id.value, Group));
            if (SourceIndex >= Regular || !Starts.IsValidIndex(SourceIndex))
            { Gap(Database, FString::Printf(TEXT("chapter %d extra record %d: source insertion coordinates unavailable"), Chapter.id.value, SourceIndex)); continue; }
            fd2::Spawn Spawn;
            Spawn.unit = MakeUnit(Reader, Seed(Reader.Int(Record, TEXT("portrait"))), Record, GrowthRows, Learning, Database);
            Spawn.unit.cell = Reader.Cell(Reader.Object(Starts[SourceIndex], TEXT("source unit start")));
            Spawn.entryTurn = 1;
            Spawn.activationEvent = -1;
            Spawn.activationGroup = Group;
            Spawn.startsActive = Group == 0 || InitialGroups.contains(Group);
            Chapter.spawns.push_back(std::move(Spawn));
        }
        for (const auto& Event : Reader.Array(Map, TEXT("turn_events")))
        {
            const auto EventRow = Reader.Object(Event, TEXT("turn event"));
            const int Turn = Reader.Int(EventRow, TEXT("turn"));
            const int Id = Reader.Int(EventRow, TEXT("event_id"));
            const int RawCamp = Reader.Int(EventRow, TEXT("camp"));
            if (Turn == 255 && Id == 255) continue;
            Chapter.turnEvents.push_back({Turn, SourceCamp(RawCamp, Reader), Id});
        }
        if (Chapter.next.value < 0 && Chapter.id.value != 30)
            Gap(Database, FString::Printf(TEXT("chapter %d transition is source-controlled and not yet bound"), Chapter.id.value));
        Database.chapters.push_back(std::move(Chapter));
    }
    if (Database.chapters.size() != 30) Reader.Fail(TEXT("Selected DOS source requires 30 gameplay chapter descriptors"));
    if (Json->HasField(TEXT("unresolved_rules")))
        for (const auto& Value : Reader.Array(Json, TEXT("unresolved_rules")))
            if (Value->Type == EJson::String) Gap(Database, Value->AsString());
    if (!Error.IsEmpty()) return false;
    // Append only after validating the complete original215-record table.
    Database.items.push_back(fd2::MakeEasyExperiencePill());
    Database.items.push_back(fd2::MakeEasyRunningPill());
    Out = std::move(Database);
    return true;
}

bool FFd2DosDatabase::BuildSourceRuntimeData(const TSharedPtr<FJsonObject>& Json, const fd2::Database& Data,
                                            fd2::SourceRuntimeData& Out, FString& Error)
{
    Error.Reset(); FReader Reader{Error}; fd2::SourceRuntimeData Result;
    auto Address = [&](const FObject& Row, const TCHAR* Key)
    {
        const FString Value = Reader.String(Row,Key);
        TCHAR* End = nullptr;
        const uint64 Parsed = FCString::Strtoui64(*Value,&End,0);
        if (Value.IsEmpty() || !End || *End || Parsed == 0 || Parsed > 0xffffffffull)
            Reader.Fail(FString::Printf(TEXT("Invalid source address %s"),Key));
        return static_cast<uint32>(Parsed);
    };
    auto HexBytes = [&](const FObject& Row, const TCHAR* Key, std::vector<uint8>& Destination)
    {
        const FString Text = Reader.String(Row,Key);
        if (Text.Len()%2) { Reader.Fail(TEXT("Odd raw hexadecimal byte string")); return; }
        auto Nibble=[](TCHAR C)->int { if(C>='0'&&C<='9')return C-'0'; if(C>='a'&&C<='f')return C-'a'+10; if(C>='A'&&C<='F')return C-'A'+10; return -1; };
        for(int I=0;I<Text.Len();I+=2)
        {
            const int Hi=Nibble(Text[I]),Lo=Nibble(Text[I+1]);
            if(Hi<0||Lo<0) { Reader.Fail(TEXT("Invalid raw hexadecimal byte string")); return; }
            Destination.push_back(static_cast<uint8>((Hi<<4)|Lo));
        }
    };
    const auto& Chapters = Reader.Array(Json,TEXT("chapters"));
    if (Chapters.Num() != 30) Reader.Fail(TEXT("Source dispatch requires all 30 chapters"));
    for (const auto& Value : Chapters)
    {
        const auto Row = Reader.Object(Value,TEXT("source chapter"));
        const int Id = Reader.Int(Row,TEXT("id"));
        if (Id < 1 || Id > 30 || Result.introEntries[Id-1]) { Reader.Fail(TEXT("Duplicate/invalid source chapter identity")); continue; }
        Result.introEntries[Id-1] = Address(Row,TEXT("intro_function"));
        Result.outroEntries[Id-1] = Address(Row,TEXT("outro_function"));
        Result.gateEntries[Id-1] = Address(Row,TEXT("gate_function"));
    }
    const FObject* Events = nullptr; const FObject* Programs = nullptr;
    if (!Json || !Json->TryGetObjectField(TEXT("events"),Events) || !(*Events)->TryGetObjectField(TEXT("programs"),Programs))
        Reader.Fail(TEXT("Source event table is absent"));
    else for (const auto& Value : Reader.Array(*Programs,TEXT("D_events")))
    {
        const auto Row = Reader.Object(Value,TEXT("source D program"));
        const int Id = Reader.Int(Row,TEXT("index"));
        if (Id < 0 || Id >= 90 || Result.eventEntries[Id]) { Reader.Fail(TEXT("Duplicate/invalid D table identity")); continue; }
        Result.eventEntries[Id] = Address(Row,TEXT("entry"));
    }
    for (const auto& Value : Reader.Array(Json,TEXT("maps")))
    {
        const auto Row = Reader.Object(Value,TEXT("source field")); fd2::SourceFieldData Field;
        Field.map = fd2::MapId(Reader.Int(Row,TEXT("id")));
        Field.width = Reader.Int(Row,TEXT("width")); Field.height = Reader.Int(Row,TEXT("height"));
        HexBytes(Row,TEXT("control_raw"),Field.control);
        HexBytes(Row,TEXT("field_raw_hex"),Field.cells);
        HexBytes(Row,TEXT("shape_controls_raw_hex"),Field.shapeControls);
        if (!Field.cells.empty() && Field.cells.size() != 4u + 4u * Field.width * Field.height)
            Reader.Fail(TEXT("Source field raw bytes do not match its dimensions"));
        if (!Field.shapeControls.empty() && Field.shapeControls.size() % 4)
            Reader.Fail(TEXT("Source shape-control bytes must contain four-byte records"));
        Result.fields.push_back(std::move(Field));
    }
    const FObject* Ui = nullptr; const FObject* Interiors = nullptr;
    const FObject* Church = nullptr; const FObject* Revival = nullptr;
    if (Json->TryGetObjectField(TEXT("ui"),Ui)
        && (*Ui)->TryGetObjectField(TEXT("interiors"),Interiors)
        && (*Interiors)->TryGetObjectField(TEXT("church"),Church)
        && (*Church)->TryGetObjectField(TEXT("revival"),Revival))
    {
        for (const auto& Value : Reader.Array(*Revival,TEXT("coefficients")))
        {
            const int Coefficient = Reader.Integer(Value,TEXT("revival coefficient"));
            if (Coefficient < -32768 || Coefficient > 32767)
                Reader.Fail(TEXT("Source revival coefficient is not a signed 16-bit value"));
            Result.revivalCoefficients.push_back(Coefficient);
        }
    }
    const auto& GrowthRows = Reader.Array(Json,TEXT("growth"));
    const auto& Learning = Reader.Array(Json,TEXT("learning"));
    for (const auto& Value : Reader.Array(Json,TEXT("promotion_forms")))
    {
        const auto Row=Reader.Object(Value,TEXT("source promotion form"));
        fd2::SourcePromotionForm Form;
        Form.form=fd2::ResourceIndex(Reader.Int(Row,TEXT("form")));
        Form.job=Reader.Int(Row,TEXT("job")); Form.moveBonus=Reader.Int(Row,TEXT("move_bonus"));
        const int GrowthId=Reader.Int(Row,TEXT("growth_id"));
        if(Form.form.value<32 || Form.form.value>=68 || !GrowthRows.IsValidIndex(GrowthId))
        { Reader.Fail(TEXT("Invalid source promotion form or growth identity")); continue; }
        Form.growth=Growth(Reader,Reader.Object(GrowthRows[GrowthId],TEXT("promotion growth")),Learning);
        Result.promotionForms.push_back(std::move(Form));
    }
    const FObject* Promotion=nullptr;
    if(Church && (*Church)->TryGetObjectField(TEXT("promotion"),Promotion))
        for(const auto& Value:Reader.Array(*Promotion,TEXT("special_items_by_form")))
            Result.specialPromotionItems.emplace_back(Reader.Integer(Value,TEXT("special promotion item")));
    for (const auto& Value : Reader.Array(Json,TEXT("party")))
    {
        const auto Row = Reader.Object(Value,TEXT("named source constructor"));
        auto Unit = MakeUnit(Reader,Row,nullptr,GrowthRows,Learning,Data);
        Unit.camp = fd2::Camp::Friend;
        Result.characterTemplates.push_back(std::move(Unit));
    }
    if (!Error.IsEmpty()) return false;
    Out = std::move(Result); return true;
}

TArray<int32> FFd2DosDatabase::NameGlyphs(const TSharedPtr<FJsonObject>& Json, const FString& Collection, int32 Id)
{
    if(Collection==TEXT("items") && fd2::IsEasyPill(Id))return Fd2DosEasyItems::Name(Id);
    const FArray* Rows = nullptr;
    if (!Json || !Json->TryGetArrayField(Collection, Rows)) return {};
    for (const auto& Value : *Rows)
    {
        if (Value->Type != EJson::Object) continue;
        const auto Row = Value->AsObject();
        double RowId = -1;
        if (!Row->TryGetNumberField(TEXT("id"), RowId) || RowId != Id) continue;
        const FArray* Glyphs = nullptr;
        if (!Row->TryGetArrayField(TEXT("name_glyphs"), Glyphs)) return {};
        TArray<int32> Result;
        for (const auto& Glyph : *Glyphs) if (Glyph->Type == EJson::Number) Result.Add(static_cast<int32>(Glyph->AsNumber()));
        return Result;
    }
    return {};
}

TArray<int32> FFd2DosDatabase::TextTokens(const TSharedPtr<FJsonObject>& Json, int32 Chunk, int32 Entry)
{
    const FObject* Text = nullptr; const FArray* Chunks = nullptr;
    if (!Json || !Json->TryGetObjectField(TEXT("text"), Text) || !(*Text)->TryGetArrayField(TEXT("chunks"), Chunks)) return {};
    for (const auto& Value : *Chunks)
    {
        if (Value->Type != EJson::Object) continue;
        const auto Row = Value->AsObject(); double Id = -1;
        if (!Row->TryGetNumberField(TEXT("id"), Id) || Id != Chunk) continue;
        const FArray* Strings = nullptr;
        if (!Row->TryGetArrayField(TEXT("strings"), Strings) || !Strings->IsValidIndex(Entry) || (*Strings)[Entry]->Type != EJson::Array) return {};
        TArray<int32> Result;
        for (const auto& Token : (*Strings)[Entry]->AsArray()) if (Token->Type == EJson::Number) Result.Add(static_cast<int32>(Token->AsNumber()));
        return Result;
    }
    return {};
}


bool FFd2DosDatabase::BuildSourceRosterPrototype(const FObject& Json,const fd2::Database& Data,
                                                std::span<const uint8> Raw26,fd2::Cell Cell,fd2::Unit& Out,FString& Error)
{
    Error.Reset();FReader Reader{Error};
    if(Raw26.size()!=26){Error=TEXT("Source E398 requires its exact26-byte row");return false;}
    const int32 Form=Raw26[1];FObject Seed;
    if(Form<68){const FObject* Table=nullptr;
        if(!Json->TryGetObjectField(TEXT("source_roster_templates"),Table))
        {Error=TEXT("Source E398 named-table access has no original contiguous68-row projection");return false;}
        const auto& Rows=Reader.Array(*Table,TEXT("named"));
        if(Rows.Num()!=68){Error=TEXT("Source E398 named-table extent differs from its original form domain");return false;}
        Seed=Reader.Object(Rows[Form],TEXT("E398 named seed"));
    }else{const auto& Rows=Reader.Array(Json,TEXT("enemies"));
        if(!Rows.IsValidIndex(Form-68)){Error=TEXT("Source E398 monster form is absent");return false;}
        Seed=Reader.Object(Rows[Form-68],TEXT("E398 monster seed"));}
    auto Row=MakeShared<FJsonObject>();Row->SetNumberField(TEXT("portrait"),Form);Row->SetNumberField(TEXT("level"),Raw26[4]);
    Row->SetNumberField(TEXT("camp"),Raw26[0]);Row->SetNumberField(TEXT("roster_record_index"),0);
    Row->SetNumberField(TEXT("drop_kind"),Raw26[22]);Row->SetNumberField(TEXT("drop_value"),Raw26[23]|(Raw26[24]<<8));
    FArray Items,Spells,Behavior;
    for(int32 I=5;I<13;++I)Items.Add(MakeShared<FJsonValueNumber>(Raw26[I]));
    for(int32 I=13;I<17;++I)Spells.Add(MakeShared<FJsonValueNumber>(Raw26[I]));
    Behavior.Add(MakeShared<FJsonValueNumber>(Raw26[17]));Behavior.Add(MakeShared<FJsonValueNumber>(Raw26[18]));
    Row->SetArrayField(TEXT("items"),Items);Row->SetArrayField(TEXT("spells_raw"),Spells);Row->SetArrayField(TEXT("behavior_raw"),Behavior);
    auto Unit=MakeUnit(Reader,Seed,Row,Reader.Array(Json,TEXT("growth")),Reader.Array(Json,TEXT("learning")),Data);
    if(!Error.IsEmpty())return false;
    Unit.hp=static_cast<uint16>(Unit.hp);Unit.maxHp=static_cast<uint16>(Unit.maxHp);
    Unit.mp=static_cast<uint16>(Unit.mp);Unit.maxMp=static_cast<uint16>(Unit.maxMp);
    Unit.cell=Cell;Out=std::move(Unit);return true;
}
