#include "test.h"
#include "workbook_cases.h"
#include "core/zip.h"
#include "core/numeric.h"
#include "io/measurement.h"
#include "io/session.h"
#include "io/workbook.h"
#include <algorithm>
#include <cmath>
#include <sstream>

namespace {
px::Text hexBytes(std::string_view hex) {
    auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'A' + 10; };
    px::Text bytes;
    for (size_t i = 0; i < hex.size(); i += 2) bytes += char(digit(hex[i]) * 16 + digit(hex[i + 1]));
    return bytes;
}

void workbookValues() {
    using namespace px;
    Text error;
    const Grid rows{{"VG", "VD [V]", "ID [uA]"},
                    {5., 0., 0.},
                    {5., .05, 1.},
                    {5., .1, 2.},
                    {5., .2, 4.},
                    {5., .7, 7.7},
                    {5., .8, 7.8},
                    {5., .9, 7.9},
                    {5., 1., 8.}};
    auto parts = readZip(writeWorkbook({{"Output", rows}}, error), error);
    auto& rels = parts.at("xl/_rels/workbook.xml.rels");
    rels.insert(rels.find("</Relationships>"),
                "<Relationship Id='shared' Type='http://schemas.openxmlformats.org/officeDocument/2006/"
                "relationships/sharedStrings' Target='sharedStrings.xml'/>");
    const Text ns = "http://schemas.openxmlformats.org/spreadsheetml/2006/main";
    const Text strict = "http://purl.oclc.org/ooxml/spreadsheetml/main";
    auto& sheet = parts.at("xl/worksheets/sheet1.xml");
    const Text body = sheet.substr(sheet.find('>') + 1), needle = "<c r=\"C9\"><v>8</v></c>";
    CHECK(body.find(needle) != Text::npos);
    std::istringstream cases(workbookCases);
    Text id, expected, xml;
    size_t count = 0;
    while (cases >> id >> expected) {
        Text location;
        if ((cases >> std::ws).peek() != '<') cases >> location;
        CHECK(std::getline(cases >> std::ws, xml));
        const bool shared = id.starts_with('S');
        const auto& uri = location == "strict" ? strict : ns;
        const Text bindings =
            location == "bare" ? "" : " xmlns='" + uri + "' xmlns:x='" + uri + "' xmlns:z='urn:critic'";
        sheet = "<worksheet" + bindings + ">" + body;
        if (location == "prefix")
            sheet.insert(0, xml);
        else if (location == "suffix")
            sheet += xml;
        else if (location == "before" || location == "after")
            sheet.insert(sheet.find(location == "before" ? "<sheetData>" : "</worksheet>"), xml);
        else {
            CHECK(location.empty() || location == "strict" || location == "bare");
            sheet.replace(sheet.find(needle), needle.size(), shared ? "<c r='C9' t='s'><v>0</v></c>" : xml);
        }
        parts["xl/sharedStrings.xml"] = "<sst" + bindings + ">" + (shared ? xml : "") + "</sst>";
        const auto bytes = writeZip(parts, error);
        const auto typed = readWorkbook(bytes, error);
        const bool reject = expected == "reject";
        if (reject != typed.empty())
            std::fprintf(stderr, "Unexpected workbook result in %s: %s\n", id.c_str(), error.c_str());
        CHECK(reject ? typed.empty() && error == "Malformed workbook XML" : typed.size() == 1 && error.empty());
        const auto measured = readMeasurement("Output.xlsx", bytes, error);
        CHECK(reject ? measured.empty() && error == "Malformed workbook XML"
                     : measured.size() == 1 && error.empty());
        ++count;
        if (reject) continue;
        if (id.starts_with('A')) CHECK(typed[0].rows == rows);
        const auto tag = std::string_view(xml).substr(0, xml.find('>'));
        const bool text = shared || tag.find(" t=\"inlineStr\"") != tag.npos || tag.find(" t=\"str\"") != tag.npos;
        const auto& cell = typed[0].rows.at(8).at(2);
        const auto* current = measured[0].get(Role::ID);
        CHECK(current && current->size() == 8);
        if (expected == "blank") {
            CHECK(cell == (text ? Cell(Text{}) : Cell{}) && std::isnan(current->back()));
        } else {
            CHECK(expected == "8" || expected == "8.01");
            const double amps = expected == "8" ? 8e-6 : 8.01e-6;
            CHECK(current->back() == amps);
            CHECK(cell == (text ? Cell(expected) : Cell(expected == "8" ? 8. : 8.01)));
            if (id.starts_with('N')) {
                const auto& neighbor = typed[0].rows.at(8).at(3);
                CHECK(neighbor == (id == "N3" ? Cell(Text{}) : Cell{}));
            }
        }
    }
    CHECK(count == 189);
    // Test scope above the cell, including documents that never use a default namespace.
    const Text extension = "<x:extLst><x:ext uri='urn:test'><z:payload note='a > b &amp; c' xmlns:x='urn:other'>"
                           "<x:row><x:c><x:v>9</x:v></x:c></x:row></z:payload></x:ext></x:extLst>";
    for (const auto& uri : {ns, strict}) {
        const auto header = " xmlns:x='" + uri + "' xmlns:z='urn:test'>";
        parts["xl/sharedStrings.xml"] = "<x:sst" + header + extension + "<x:si><x:t>8</x:t></x:si></x:sst>";
        sheet = "<x:worksheet" + header + "<x:sheetData><x:row><x:c t='s'><x:v>0</x:v></x:c>" + extension +
                "</x:row>" + extension + "</x:sheetData>" + extension + "</x:worksheet>";
        const auto parsed = readWorkbook(writeZip(parts, error), error);
        CHECK(error.empty() && parsed.size() == 1 && parsed[0].rows == Grid{{Text("8")}});
        sheet = "<x:worksheet" + header + "<sheetData><row><c><v>9</v></c></row></sheetData></x:worksheet>";
        CHECK(readWorkbook(writeZip(parts, error), error).empty() && error == "Malformed workbook XML");
    }
    std::printf("PASS %zu XLSX typed and measurement probes, transitional and strict namespace scope\n", count);
}

void measurementBoundaries() {
    using namespace px;
    Text error;
    // Exact half-ULPs after mV/mA conversion. The even neighbors lie on
    // opposite sides of the two ties, including for negative current.
    const Text gate = "1000.00000000000011102230246251565404236316680908203125";
    const Text current = "-1000.00000000000033306690738754696212708950042724609375";
    auto checkTies = [&](std::string_view file, const Text& bytes) {
        const auto sweeps = readMeasurement(file, bytes, error);
        CHECK(error.empty() && sweeps.size() == 1 && sweeps[0].columns.size() == 2);
        CHECK(sweeps[0].get(Role::VG) && sweeps[0].get(Role::VG)->at(0) == 1.);
        CHECK(sweeps[0].get(Role::ID) && sweeps[0].get(Role::ID)->at(0) == -0x1.0000000000002p0);
    };
    for (char sep : {',', '\t'}) {
        Text bytes = "\xef\xbb\xbf\"VG [mV]\",ID [mA],Note\r\n" + gate + "," + current + ",\"試料\r\nµA\"";
        std::ranges::replace(bytes, ',', sep);
        const auto file = sep == ',' ? "ties.csv" : "ties.tsv";
        checkTies(file, bytes);
        bytes.pop_back();
        CHECK(readMeasurement(file, bytes, error).empty() && error == "Line 2: Unterminated quoted cell");
    }
    auto parts = readZip(writeWorkbook({{"Trace", {}}}, error), error);
    auto book = [&](const Text& row) {
        parts.at("xl/worksheets/sheet1.xml") =
            "<worksheet><sheetData><row><c t='inlineStr'><is><r><t>VG</t></r><r><t> [mV]</t></r></is></c>"
            "<c t='str'><v>ID [mA]</v></c></row>" +
            row + "</sheetData></worksheet>";
        return writeZip(parts, error);
    };
    checkTies("ties.xlsx", book("<row><c><v>" + gate + "</v></c><c><f>A2</f><v>" + current + "</v></c></row>"));
    const auto rich = book("<row><c><v>5000</v></c><c t='inlineStr'><is><r><t>8</t></r><r><t>.01</t></r>"
                           "<rPh sb='0' eb='1'><t>9</t></rPh></is></c></row>");
    const auto typed = readWorkbook(rich, error);
    CHECK(error.empty() && typed.size() == 1 && std::get<Text>(typed[0].rows.at(1).at(1)) == "8.01");
    const auto measured = readMeasurement("rich.xlsx", rich, error);
    CHECK(error.empty() && measured.size() == 1 && measured[0].get(Role::ID));
    CHECK(measured[0].get(Role::ID)->at(0) == 8.01e-3);
    const auto blanks = book("<row><c><v/></c><c t='inlineStr'><is/></c><c/></row>");
    const auto empty = readWorkbook(blanks, error);
    CHECK(error.empty() && empty.size() == 1 && empty[0].rows.at(1) == Vector<Cell>({Cell{}, Text{}, Cell{}}));
    for (auto row : {"<row><c t='inlineStr'><is><t>8</t></is><is><t>.01</t></is></c></row>",
                     "<row><c t='n'><t>8</t><t>.01</t></c></row>",
                     "<row><c t='str'><t>8</t></c></row>",
                     "<row><c t='inlineStr'><is><t>8</t><t>.01</t></is></c></row>",
                     "<row><c t='inlineStr'><is><r><t>8</t><t>.01</t></r></is></c></row>",
                     "<row><c t='inlineStr'><is><rPr><t>8</t></rPr></is></c></row>",
                     "<row><c t='inlineStr'><f><is><t>8</t></is></f></c></row>",
                     "<row><c><v>8<r>.01</r></v></c></row>",
                     "<row><c><is><t>8</t></is></c></row>",
                     "<row><c t='inlineStr'><v>8</v></c></row>",
                     "<row><c t='inlineStr'><t/><is><t>8</t></is></c></row>",
                     "<row><c t='inlineStr'><is><t>8</t></is><t>.01</t></c></row>",
                     "<row><c t='inlineStr'><is/><is><t>8</t></is></c></row>",
                     "<row><c t='inlineStr'><is><t>8</t></is><is/></c></row>",
                     "<row><c t='inlineStr'><is/><v/></c></row>",
                     "<row><c><v/><is/></c></row>",
                     "<row><c><v>2</v><v>3</v></c></row>",
                     "<row><c><v/><v>3</v></c></row>",
                     "<row><c><v>2</v><is><t>3</t></is></c></row>",
                     "<row><c><is><t>2</t></is><v>3</v></c></row>",
                     "<row r='1048577'/>",
                     "<row r='18446744073709551616'/>",
                     "<row><c r='XFE2'/></row>"}) {
        const auto bad = book(row);
        CHECK(readWorkbook(bad, error).empty() && error == "Malformed workbook XML");
        CHECK(readMeasurement("bad.xlsx", bad, error).empty() && error == "Malformed workbook XML");
    }
}
} // namespace

void test_io() {
    using namespace px;
    measurementBoundaries();
    workbookValues();
    px::Text error;
    CHECK(measurementExtension("測定.CsV") == ".csv" && measurementExtension("IV.TSV") == ".tsv");
    CHECK(measurementExtension("IV.Txt") == ".txt" && measurementExtension("IV.DAT") == ".dat");
    CHECK(measurementExtension("lot.3/IV.XLSX") == ".xlsx" && measurementExtension("lot.csv/IV").empty());
    CHECK(readMeasurement("IV.CSV.BAK", "VG,ID\n1,2", error).empty());
    CHECK(error == "Unsupported measurement file extension: .bak");
    {
        auto load = [&](const Text& geometry) {
            return readSession(R"({"version":2,"cohorts":[{"name":"Lot","substrates":[],"geometry":{)" + geometry +
                                   "}}]}",
                               error);
        };
        auto session = load(R"("layers":[{"epsilonR":3.9,"thicknessNm":100}])");
        CHECK(error.empty() && session.cohorts.size() == 1);
        auto& g = session.cohorts.front().geometry;
        CHECK(g.layers.size() == 1 && g.layers[0].epsilonR == 3.9 && g.layers[0].thicknessNm == 100);
        g.layers.push_back({20, 20});
        g.layers.push_back({4, missing});
        auto saved = writeSession(session, error);
        g.layers.emplace_back();
        CHECK(writeSession(session, error) == saved);
        const auto back = readSession(saved, error);
        CHECK(error.empty() && back.cohorts.size() == 1);
        const auto& layers = back.cohorts[0].geometry.layers;
        CHECK(layers.size() == 3 && layers[0].epsilonR == 3.9 && layers[1].thicknessNm == 20);
        CHECK(layers[2].epsilonR == 4 && std::isnan(layers[2].thicknessNm));
        auto mixed = load(R"("layers":[{"epsilonR":7}])");
        const auto selected = inheritGeometry(g, mixed.cohorts[0].geometry);
        CHECK(selected.layers.size() == 1 && selected.layers[0].epsilonR == 7 &&
              std::isnan(selected.layers[0].thicknessNm));
        CHECK(writeSession(mixed, error).find("thicknessNm") == Text::npos);
        for (auto bad : {R"("layers":[{"epsilonR":0}])", R"("layers":[{"thicknessNm":-1}])", R"("layers":[3])",
                         R"("layers":{})"})
            CHECK(load(bad).cohorts.empty() && !error.empty());
    }
    {
        auto session = readSession(
            R"({"version":2,"cohorts":[{"name":"C","substrates":[{"name":"S","devices":[{"name":"D","files":[]}]}]}]})",
            error);
        auto& c = session.cohorts.at(0);
        auto& d = c.substrates.at(0).devices.at(0);
        CHECK(!d.excluded && d.geometry.regime == Regime::auto_);
        const auto defaults = writeSession(session, error);
        CHECK(defaults.find("excluded") == Text::npos && defaults.find("regime") == Text::npos);
        c.geometry.regime = Regime::lin;
        CHECK(inheritGeometry(c.geometry, d.geometry).regime == Regime::lin);
        d.geometry.regime = Regime::sat;
        d.geometry.layers = {{4, 100, "SiO₂"}, {missing, missing, "Draft"}};
        d.excluded = true;
        const auto saved = writeSession(session, error);
        const auto back = readSession(saved, error);
        const auto& cohort = back.cohorts.at(0);
        const auto& device = cohort.substrates.at(0).devices.at(0);
        CHECK(error.empty() && cohort.geometry.regime == Regime::lin && device.excluded);
        CHECK(inheritGeometry(cohort.geometry, device.geometry).regime == Regime::sat);
        CHECK(device.geometry.layers.size() == 2 && device.geometry.layers[0].label == "SiO₂" &&
              device.geometry.layers[1].label == "Draft");
    }
    // Independent DEFLATE encodings produced by System.IO.Compression for synthetic sequences.
    auto packed = hexBytes(
        "504B03041400000008000000212A342A6E5A070000000C0000000500000066697865644B4C4A4E842100"
        "504B03041400000008000000212A1B0C6DCBDC000000B10300000700000064796E616D696365D34B1283300C03D0B341"
        "294D532867D0FD2FD1114E6C69BA8164C3933F600156000F00D8F8C0F37E628F175EE38D360F78E709BD8EF8C819875E"
        "70E20B5C0016DE080E72A2C9162CB4E2C67B00463888815C80839C68B2050BADB8F11E80117AD47B97497090134DB660"
        "A11537DE0330428B7A7B35787436D0640B165A71E33D0023EC516FAB06779F6A0E74C2422B6EBC0760842DEADDABC1CDA"
        "7DAFFD74976E9948F09EF0118618D7AEF32A3C1A3B373AA39D05A27D925DD655B650DC00857D47B97190D1E9D9D53CD"
        "81D63AC92EE92EDB2ADBCF84832EEBBD7E504B010214001400000008000000212A342A6E5A070000000C00000005000000"
        "00000000000000000000000000006669786564504B010214001400000008000000212A1B0C6DCBDC000000B10300000700"
        "0000000000000000000000002A00000064796E616D6963504B05060000000002000200680000002B0100000000");
    auto files = readZip(packed, error);
    CHECK(files.at("fixed") == "abcabcabcabc");
    px::Text sequence;
    for (int i = 0; i < 120; ++i) {
        sequence += Text(i % 13 + 1, 'a');
        sequence += char('A' + i % 15);
    }
    CHECK(files.at("dynamic") == sequence);
    auto excessive = packed;
    const auto directory = excessive.find("PK\x01\x02");
    CHECK(directory != Text::npos);
    excessive.replace(directory + 24, 4, "\x01\x00\x00\x20", 4); // 512 MiB + 1 before any inflation.
    CHECK(readZip(excessive, error).empty() && error == "Expanded workbook exceeds 512 MiB");
    auto invalidBlock = packed;
    invalidBlock[35] = char(7); // Reserved DEFLATE block kind in the first entry.
    CHECK(readZip(invalidBlock, error).empty() && error == "Invalid or unsupported ZIP/DEFLATE data");
    CHECK(readZip(std::string_view(packed).substr(0, 40), error).empty() && !error.empty());
    packed = writeZip(files, error);
    CHECK(readZip(packed, error) == files);
    auto payload = packed.find(sequence);
    CHECK(payload != packed.npos);
    packed[payload] ^= 1;
    CHECK(readZip(packed, error).empty() && error.find("CRC") != error.npos);

    const auto quotedTitle = readMeasurement(
        "sweep.txt", "SetupTitle\t\"sample,,,,,,,,,,,,,,,,,,,\"\nDataName\tVG\tID\nDataValue\t0\t1e-9\n", error);
    CHECK(error.empty() && quotedTitle.size() == 1 && quotedTitle[0].get(Role::ID)->front() == 1e-9);

    const auto blocks = readMeasurement(
        "cohort/L50/dev.csv",
        "\xef\xbb\xbfSetupTitle,\"run, \"\"one\"\"\"\r\n"
        "SetupParameters,Measurement.Bias.Source,0.25,0,0\n"
        "SetupParameters,Channel.VName,Vd,Vs,Vg\nSetupParameters,VGS_step,2\n"
        "SetupParameters,Frequency,1e6\nSetupParameters,IntegrationTime,20ms\nTimestamp,2026-01-01\n"
        "DataName,V_G [V],DrainI (µA),Is [A],IG [nA]\n"
        "DataValue,1,2,3,4\nDataValue,2,NaN,4,5\n"
        "SetupTitle,second\nMeasurement.Bias,VDS,-2\nDataName,VD [V],ID [pA],IS [A]\nDataValue,2,3,4\n",
        error);
    CHECK(blocks.size() == 2 && blocks[0].name == "run, \"one\"");
    CHECK(blocks[0].meta.at("VDS") == "0.25" && blocks[0].meta.at("VGS_step") == "2");
    CHECK(blocks[0].meta.at("integration_time") == "20ms" && blocks[0].meta.at("timestamp") == "2026-01-01");
    CHECK(blocks[0].meta.at("L_um") == "50");
    CHECK(blocks[0].get(Role::VG)->at(1) == 2 && blocks[0].get(Role::ID)->at(0) == 2e-6);
    CHECK(std::isnan(blocks[0].get(Role::ID)->at(1)) && blocks[0].diagnostics.size() == 2);
    CHECK(blocks[0].diagnostics.back() == "L inferred from path");
    CHECK(blocks[1].meta.at("VDS") == "-2" && !blocks[1].meta.contains("frequency_Hz"));
    CHECK(blocks[1].get(Role::VD)->at(0) == 2 && blocks[1].get(Role::ID)->at(0) == 3e-12);
    const auto currents = readMeasurement(
        "曲線.csv",
        "Vg,ID [kA],IG\n0,NaN,1e-12\n1,+inf,1e-12\n2,-inf,1e-12\n3,1e308,1e-12\n4,0,1e-12\n5,-1e-9,1e-12\n",
        error);
    CHECK(error.empty() && currents.size() == 1);
    const auto& amps = *currents.front().get(Role::ID);
    CHECK(amps.size() == 6 && amps[4] == 0 && amps[5] == -1e-6);
    for (size_t i = 0; i < 4; ++i) CHECK(std::isnan(amps[i]));
    CHECK(currents.front().diagnostics.size() == 1 &&
          currents.front().diagnostics.front() == "ID [kA]: 4 missing or non-finite value(s), first at row 2");
    // Every recognized role shifts the decimal before the one binary64 rounding.
    const auto scaled = readMeasurement("units.csv",
                                        "VG [mV],VD {mV},ID [mA],IG [µA] (μA),IS [nA]\n"
                                        "51,51.000000000000004,5.1e1,5.1e4,+51E6\n"
                                        "1e310,0,-1e-320,NaN,1x\n",
                                        error);
    CHECK(error.empty() && scaled.size() == 1 && scaled[0].columns.size() == 5);
    for (const auto& col : scaled[0].columns)
        CHECK(col.values.front() == (col.role == Role::VD ? std::nextafter(.051, 1.) : .051));
    CHECK(scaled[0].get(Role::VG)->back() == 1e307 && scaled[0].get(Role::ID)->back() == -1e-323 &&
          std::isnan(scaled[0].get(Role::IS)->back()) && std::isnan(scaled[0].get(Role::IG)->back()));
    Text extreme = "Timestamp,VG [mV],ID [mA]\n";
    for (int i = 0; i < 205; ++i) extreme += "10:00,1e310,-1e310\n";
    const auto inferred = readMeasurement("extreme.csv", extreme, error);
    CHECK(error.empty() && inferred.size() == 1 && inferred[0].diagnostics.empty() &&
          *inferred[0].get(Role::ID) == Vector<double>(205, -1e307));
    for (auto label : {"ID [pA] (nA)", "ID {nA} [pA]", "ID [pA] [V]", "ID (pA]"}) {
        auto sweeps = readMeasurement("bad.csv", Text("V,") + label + "\n1,4", error);
        CHECK(error.empty() && sweeps.size() == 1 && sweeps[0].diagnostics.size() == 1 &&
              sweeps[0].diagnostics[0].find(label) != Text::npos && std::isnan(sweeps[0].get(Role::ID)->front()));
    }
    const auto truncated = readMeasurement("pad.csv", ", ,\n SETUPTITLE , My Trace,,\nV,ID\n1,2\n", error);
    CHECK(error.empty() && truncated.size() == 1 && truncated[0].columns.empty() &&
          truncated[0].diagnostics == Vector<Text>{"Expected DataName before measurement columns"});
    // Only a bound tagged header owns samples. Keep a rejected block's name occupied
    // so a later repeat retains its original ordinal.
    const Text head = "DataName,V,ID [pA]\n", point = "DataValue,-5.1e1,+4E0\n";
    for (auto middle : {"Width,.01,mm\n", "DataNam,V,ID\n", "V,ID\n", "DataName\n", "DataName,V,VG,ID\n"}) {
        auto runs =
            readMeasurement("packed.csv",
                            "SetupTitle,First\nWidth,.01,mm\n" + head + point + middle +
                                "DataValue,1,400\nSetupTitle,First\nWidth,.01,mm\n" + head + "DataValue,1,400\n",
                            error);
        CHECK(error.empty() && runs.size() == 3 && runs[0].name == "First" && runs[1].name == "First [2]" &&
              runs[2].name == "First [3]");
        const auto collisions =
            readMeasurement("repeated.csv",
                            "SetupTitle,A [2]\nDataName,VG,ID\nDataValue,1,1\n"
                            "SetupTitle,A\nDataName,VG,ID\nDataValue,2,2\nDataName,VG,ID\nDataValue,3,3\n"
                            "SetupTitle,A [3]\nDataName,VG,ID\nDataValue,4,4\n",
                            error);
        CHECK(error.empty() && collisions.size() == 4 && collisions[0].name == "A [2]" &&
              collisions[1].name == "A" && collisions[2].name == "A [3]" && collisions[3].name == "A [3] [2]");
        CHECK(*runs[0].get(Role::ID) == Vector<double>{4e-12} && runs[0].meta.at("W_um") == "10" &&
              !runs[1].diagnostics.empty() && runs[1].columns.empty() && runs[2].get(Role::ID)->front() == 4e-10);
    }
    for (auto record : {"SetupTitl,Lost\n", "SetupTitle,\n"}) {
        auto runs = readMeasurement("scopes.csv",
                                    "SetupTitle,First\n" + head + point + record + head + point +
                                        "SetupTitle,Next\n" + head + point,
                                    error);
        CHECK(error.empty() && runs.size() == 3 && runs[0].name == "First" && runs[0].get(Role::ID)->size() == 1 &&
              runs[1].columns.empty() && !runs[1].diagnostics.empty() && runs[2].name == "Next" &&
              runs[2].get(Role::ID));
    }
    for (auto record : {"DataVal,1,2\n", "1,2\n", "DataValue\n", "DataValue,1\n", "DataValue,,\n",
                        "DataValue,1,2,3\n", "DataValue,DataValue,1,2\n"}) {
        auto runs = readMeasurement("samples.csv", "SetupTitle,Lost\n" + head + point + record + point, error);
        CHECK(error.empty() && runs.size() == 1 && runs[0].columns.empty() && !runs[0].diagnostics.empty());
    }
    for (auto prefix : {"SetupTitl,First\n", "SetupTitle,\n", "MetaData,SetupTitle,First\n"}) {
        const auto runs = readMeasurement("initial.csv", prefix + head + point, error);
        CHECK(error.empty() && runs.size() == 1 && runs[0].columns.empty() && !runs[0].diagnostics.empty());
    }
    for (auto prefix : {"SetupTitle,First\n", "SetupTitle,First\nDataName,V,C\n"}) {
        const auto runs = readMeasurement("empty.csv", Text(prefix) + "SetupTitle,First\n" + head + point, error);
        CHECK(error.empty() && runs.size() == 2 && !runs[0].diagnostics.empty() && runs[1].name == "First [2]" &&
              runs[1].get(Role::ID)->front() == 4e-12);
    }
    const auto namedMeta =
        readMeasurement("tagged.csv", "Instrument,B1500A\nSetupTitle,Run\nOperator,Lab\n" + head + point, error);
    CHECK(error.empty() && namedMeta.size() == 1 && namedMeta[0].name == "Run" &&
          namedMeta[0].meta.at("Operator") == "Lab" && namedMeta[0].diagnostics.empty());
    const auto flatMeta =
        readMeasurement("time.csv", "MetaData,Width,.01,mm\nOperator,Lab\nTime,V,ID [pA]\n09:00,-51,4", error);
    CHECK(error.empty() && flatMeta.size() == 1 && flatMeta[0].diagnostics.empty() &&
          flatMeta[0].meta.at("W_um") == "10");
    // Workbook Setup/List is one flat measurement per pair. Never borrow from a
    // tagged record or second preamble; the next named pair remains independent.
    for (bool inSetup : {false, true}) {
        Grid config = {{"Width", .01, "mm"}}, list = {{"Timestamp", "V", "ID"}, {"08:00", -1., 4.}};
        (inSetup ? config : list).push_back({"DataValue", 1., 400.});
        const auto runs =
            readMeasurement("scope.xlsx",
                            writeWorkbook({{"Setup", config},
                                           {"List", list},
                                           {"Setup(2)", {{"Width", .01, "mm"}}},
                                           {"List(2)", {{"Time", "V", "ID [pA]"}, {"08:00", -1., 400.}}}},
                                          error),
                            error);
        CHECK(error.empty() && runs.size() == 2 && runs[0].columns.empty() && !runs[0].diagnostics.empty() &&
              runs[1].name == "List(2)" && runs[1].get(Role::ID)->front() == 4e-10 &&
              runs[1].meta.at("W_um") == "10");
    }
    px::Text realistic =
        "SetupTitle,IdVg\nPrimitiveTest,Classic\n"
        "TestParameter, Channel.VName, VG, VD, VS\nTestParameter, Measurement.Bias.Source, 0, -20, 0\n"
        "MetaData,Timestamp,2026-01-01\nMetaData,Width,5furlongs\nAnalysisSetup,Default\n"
        "Dimension1,501\nDimension2,1\nDataName,VG,ID,IG\n";
    for (int i = 0; i < 501; ++i) realistic += "DataValue,1,1e-6,\n";
    auto instrument = readMeasurement("waferA/3/IdVg.csv", realistic, error);
    CHECK(instrument.size() == 1 && error.empty());
    const auto& run = instrument.front();
    CHECK(run.meta.at("VDS") == "-20" && run.meta.at("VGS") == "0");
    CHECK(run.meta.at("timestamp") == "2026-01-01" && run.meta.at("W_um") == "Unsupported length unit 'furlongs'");
    CHECK(!run.meta.contains("L_um") && !run.meta.contains("PrimitiveTest") && !run.meta.contains("Dimension1"));
    CHECK(run.get(Role::IG)->size() == 501 && std::isnan(run.get(Role::IG)->back()));
    CHECK(run.diagnostics.size() == 2 && run.diagnostics.front().starts_with("W_um:") &&
          run.diagnostics.back() == "IG: 501 missing or non-finite value(s), first at row 11");
    px::Text preamble;
    for (size_t i = 0; i < 199; ++i) preamble += "comment\n";
    const auto text = preamble + "Vd\tID [A]\n0.2\t1e-7\n";
    auto scanned = readMeasurement("scan_20um.tsv", text, error);
    CHECK(scanned.size() == 1 && scanned[0].meta.at("L_um") == "20");
    CHECK(readMeasurement("late.tsv", "comment\n" + text, error).empty() && error.find("200") != error.npos);
    CHECK(readMeasurement("amb.csv", "Vg,V_G [V],Id\n0,1,2", error).empty() &&
          error.find("V_G [V]") != error.npos);
    for (const auto sep : {',', '\t'}) {
        auto parse = [&](Text text) {
            std::ranges::replace(text, ',', sep);
            return readMeasurement(sep == ',' ? "partial.csv" : "partial.tsv", text, error);
        };
        const Text title = "SetupTitle,\"Café\r\nrun\"\r\n";
        const Text good = title + head + point;
        for (const auto& boundary : {title, Text("Width,2,mm\r\n"), head}) {
            for (const auto& torn : {Text("DataName,V,\"ID"), Text("DataValue,0,\"4\"junk"),
                                     Text("Comment,caf\xe9"), Text("DataValue,0,\xf0\x9f")}) {
                const auto runs = parse(good + boundary + torn);
                CHECK(runs.size() == 1 && runs[0].name == "Café\r\nrun" &&
                      *runs[0].get(Role::ID) == Vector<double>{4e-12});
                const auto why = torn.ends_with("ID")     ? "Unterminated quoted cell"
                                 : torn.ends_with("junk") ? "Unexpected text after quoted cell"
                                                          : "invalid Unicode sequence";
                CHECK(error.starts_with(Text(boundary == title ? "Line 7: " : "Line 6: ") + why));
            }
        }
        for (auto single : {good, Text("V,ID [pA]\r\n0,4\r\n"), Text{}})
            CHECK(parse(single + "SetupTitle,\"torn").empty() &&
                  error.find("Unterminated quoted cell") != Text::npos);
        CHECK(parse(good + "Comment,still same block\r\nDataValue,1,\"4").empty() && !error.empty());
        const auto runs = parse(good + title + head + "DataValue,1,400\r\nDataValue,2,\"400");
        CHECK(runs.size() == 1 && error.find("[2]") != Text::npos && runs[0].get(Role::ID)->size() == 1);
        CHECK(parse(good + title + head + "DataValue,1,\"400\"").size() == 2 && error.empty());
    }
    // Explicit formats and auto text use the same record grammar. Neither an
    // operator's notebook nor a damaged later header can change a closed sweep.
    for (char sep : {',', '\t'})
        for (auto ext : {sep == ',' ? "csv" : "tsv", "txt", "dat"}) {
            const Text path = Text("trace.") + ext;
            auto record = [&](Text row) {
                std::ranges::replace(row, '|', sep);
                return row + "\r\n";
            };
            const auto first = record("SetupTitle|First") + record("DataName|V|ID [pA]") + record("DataValue|1|4");
            for (size_t n : {3, 35, 65540}) {
                const Text note =
                    Text("Comment") + sep + "\"start\"\"" + Text(n, sep == ',' ? '\t' : ',') + "\r\nend\"\r\n";
                for (bool before : {false, true}) {
                    const Text prefix = (before ? note : "") + first + record("SetupTitle|Later");
                    const Text suffix = record("DataValue|2|8") + (before ? "" : note);
                    auto runs = readMeasurement(path, prefix + record("DataName|V|\"ID [pA]\"") + suffix, error);
                    CHECK(error.empty() && runs.size() == 2 && runs[0].name == "First" &&
                          runs[1].name == "Later" && *runs[0].get(Role::ID) == Vector<double>{4e-12} &&
                          *runs[1].get(Role::ID) == Vector<double>{8e-12});
                    for (auto bad : {"DataName|V|\"ID [pA]", "DataName|V|ID\xff"}) {
                        runs = readMeasurement(path, prefix + record(bad) + suffix, error);
                        CHECK(runs.size() == 1 && runs[0].name == "First" &&
                              *runs[0].get(Role::ID) == Vector<double>{4e-12});
                        CHECK(error.starts_with(before ? "Line 7: " : "Line 5: ") &&
                              error.ends_with("(block: Later)"));
                    }
                }
            }
            // An incompatible lexer may mistake punctuation in an ordinary cell for
            // a quoted field. Its error must not erase either adjacent acquisition.
            const char other = sep == ',' ? '\t' : ',';
            for (const auto& words :
                 {Text("align") + other + " \"left\" of mark", Text("4\" carrier"),
                  Text("align") + other + " \"left", Text("use ") + other + " \"near\"\"side\" then stop"}) {
                const Text comment = Text("Comment") + sep + words + "\r\n";
                const auto runs = readMeasurement(path,
                                                  first + comment + record("SetupTitle|Repeat") +
                                                      record("DataName|V|ID [pA]") + record("DataValue|2|6"),
                                                  error);
                if ((Text(ext) == "txt" || Text(ext) == "dat") && words.ends_with("\"left"))
                    CHECK(runs.empty() &&
                          error.starts_with("Ambiguous delimiter")); // Rival can be a torn pasted table.
                else
                    CHECK(error.empty() && runs.size() == 2 && *runs[0].get(Role::ID) == Vector<double>{4e-12} &&
                          *runs[1].get(Role::ID) == Vector<double>{6e-12});
            }
            // A closing quote following punctuation in a validated note is not a
            // fresh opener. Exercise both a rival torn at EOF and one that finds a
            // later closing quote. The latter can enclose the repeat in a complete
            // rival field when both interpretations require a bare quote in prose.
            for (Text nl : {"\n", "\r\n"})
                for (Text tail : {Text{}, Text(1, other)}) {
                    const auto repeat =
                        record("SetupTitle|Repeat") + record("DataName|V|ID [pA]") + record("DataValue|2|6");
                    const Text quotedKey = "\"\"\"station\"\"" + nl + "left" + tail + "\"" + sep + "checked" + nl;
                    const auto after = readMeasurement(path, quotedKey + first, error);
                    CHECK(error.empty() && after.size() == 1 && after[0].name == "First" &&
                          *after[0].get(Role::ID) == Vector<double>{4e-12});
                    for (Text body : {Text("align:") + nl + "left",
                                      Text("old \"\"run\"\"") + nl + "V" + other + "ID" + nl + "0" + other + "80",
                                      Text("previous") + nl + "DataName" + other + "V" + other + "ID" + nl +
                                          "DataValue" + other + "0" + other + "80"}) {
                        for (bool wide : {false, true}) {
                            Text note = Text("Comment") + sep + (wide ? Text("rack") + other + "7" + sep : "") +
                                        "  \"" + body + tail + "\"  " + (wide ? Text(1, sep) + "checked" : "") +
                                        nl;
                            for (Text end : {Text{}, record("Comment|done\"")}) {
                                const auto runs = readMeasurement(path, first + note + repeat + end, error);
                                if ((Text(ext) == "txt" || Text(ext) == "dat") && !end.empty() && !tail.empty()) {
                                    CHECK(runs.empty() && error.starts_with("Ambiguous delimiter"));
                                    continue;
                                }
                                CHECK(error.empty() && runs.size() == 2 && runs[0].name == "First" &&
                                      runs[1].name == "Repeat" &&
                                      *runs[0].get(Role::ID) == Vector<double>{4e-12} &&
                                      *runs[1].get(Role::ID) == Vector<double>{6e-12});
                            }
                        }
                    }
                }
            // The very same bytes can serialize a complete rival metadata cell
            // containing Repeat. An independent First cannot vouch for Repeat.
            const Text shadow = Text("Comment") + sep + "align" + other + " \"left\r\n" +
                                record("SetupTitle|Repeat") + record("DataName|V|ID [pA]") +
                                record("DataValue|2|6") + record("Comment|end\"");
            const auto intact = readMeasurement(path, first + shadow, error);
            if (Text(ext) == "txt" || Text(ext) == "dat")
                CHECK(intact.empty() && error.starts_with("Ambiguous delimiter"));
            else
                CHECK(error.empty() && intact.size() == 2 && *intact[1].get(Role::ID) == Vector<double>{6e-12});
            const auto rebound =
                readMeasurement(path,
                                record("  DataName |V|VG|ID||") + record("DataValue|1|2|80||") +
                                    record("DataName|index|V|ID [pA]||") + record("DataValue|a|1|4||"),
                                error);
            CHECK(error.empty() && rebound.size() == 2 && rebound[0].columns.empty() &&
                  !rebound[0].diagnostics.empty() && *rebound[1].get(Role::ID) == Vector<double>{4e-12});
            for (const auto& [records, diagnostic] : std::initializer_list<std::pair<Text, Text>>{
                     {"DataName|V|ID\nDataValue|0", "DataValue does not match its DataName header"},
                     {"DataName|V|ID", "Header has no data rows"},
                     {"DataName|V|V", "Ambiguous columns 'V' and 'V'"},
                     {"DataName|V [kg]|ID [kg]\nDataValue|0|4", "Unsupported unit in column V [kg]"}}) {
                const auto rejected = readMeasurement(path, record(records), error);
                CHECK(error.empty() && rejected.size() == 1 && !rejected[0].diagnostics.empty() &&
                      rejected[0].diagnostics.front() == diagnostic);
            }
            // An incidental separator in unquoted prose isn't a dialect declaration.
            const Text prose = "instrument log, rev.2\tstage 3\r\n";
            const auto flat = readMeasurement(path, prose + record("Time|V|ID [pA]") + record("now|1|4"), error);
            CHECK(error.empty() && flat.size() == 1 && *flat[0].get(Role::ID) == Vector<double>{4e-12});
            CHECK(readMeasurement(path, prose + record("Time|V|VG|ID"), error).empty() &&
                  error.starts_with("Ambiguous columns"));
            const auto header = record("\"V\"|\"ID [pA]\"");
            CHECK(readMeasurement(path, header + record("1|8"), error).size() == 1 && error.empty());
            for (const auto& invalid :
                 {header + record("1|8") + record("2|\""), record("Operator|oops\xff") + first,
                  record("x|z") + record("0|1"), record("DataName|V|\"open") + first})
                CHECK(readMeasurement(path, invalid, error).empty() && !error.empty());
        }
    // A pasted acquisition is still one operator cell, even when the opposite
    // decoder would accept it as a complete measurement in its own right.
    for (char sep : {',', '\t'})
        for (auto ext : {sep == ',' ? "csv" : "tsv", "txt", "dat"}) {
            const char other = sep == ',' ? '\t' : ',';
            auto records = [](Text s, char delimiter) {
                std::ranges::replace(s, '|', delimiter);
                return s;
            };
            const Text path = Text("capture.") + ext;
            const auto prose = records("Comment| previous calibration\n", other);
            const auto paste8 = records("SetupTitle|Old\nDataName|V|ID [pA]\nDataValue|0|8\n", other);
            const auto first4 = records("SetupTitle|First\nDataName|V|ID [pA]\nDataValue|0|4\n", sep);
            if (Text(ext) == "txt" || Text(ext) == "dat") {
                // Two disjoint quoted fields on the same line in different grammars.
                // Neither opener grants a license to split the other field later.
                const Text overlap = Text("Comment") + other + "\"x" + sep + "y\"" + other + "misc" + sep +
                                     "\"memo\n" + paste8 + "Comment" + other + "end\"\n";
                CHECK(readMeasurement(path, overlap, error).empty() && !error.empty());
                // A plausible but mixed-prefix field encloses the only apparent data.
                // Those rows are not independent corroboration of their own delimiter.
                const Text only =
                    Text("Comment") + other + " prior" + sep + "\"memo\n" + paste8 + "Comment" + other + "end\"\n";
                CHECK(readMeasurement(path, only, error).empty() && error.starts_with("Ambiguous delimiter"));
                const Text sharedQuote =
                    Text("Comment") + other + "\"operator" + sep + "\"\n" + paste8 + "Comment" + other + "end\"\n";
                CHECK(readMeasurement(path, sharedQuote, error).empty() &&
                      error.starts_with("Ambiguous delimiter"));
                // A second metadata column with punctuation does not disown the
                // quoted payload, even when the rival has real samples elsewhere.
                for (bool torn : {true, false}) {
                    const Text multi = Text("Comment") + sep + "bench" + other + " aligned" + sep + "\"memo\n" +
                                       paste8 + (torn ? "" : Text("Comment") + other + "end\"\n");
                    const auto outside = records("SetupTitle|First\nDataName|V|ID [pA]\nDataValue|0|4\n", other);
                    const auto parsed = readMeasurement(
                        path, outside + records("DataName|V|ID\nDataValue|0\n", sep) + multi, error);
                    CHECK(std::ranges::none_of(parsed,
                                               [](const auto& s) { return s.name == "Old" && s.get(Role::ID); }));
                    CHECK(!error.empty() || (!parsed.empty() && !parsed.front().diagnostics.empty()));
                }
                // Crossed record chains: a speculative opener in unquoted prose
                // closes on the opening quote of the next, real note. Its next
                // apparent record starts *inside* that note, not at a trusted title.
                const Text crossed = Text("Comment") + sep + "align" + other + " \"left\nComment" + sep + "\"\n" +
                                     paste8 + "Comment" + other + "end\"\n";
                CHECK(readMeasurement(path, crossed, error).empty() && !error.empty());
                const auto recovered = readMeasurement(path, crossed + first4, error);
                CHECK(error.empty() && recovered.size() == 1 && recovered[0].name == "First" &&
                      *recovered[0].get(Role::ID) == Vector<double>{4e-12});
                // Even without one usable sample, a bound header before the fault
                // is better evidence than a table that first appears after it.
                const auto brokenFirst = records("SetupTitle|First\nDataName|V|ID\nDataValue|0|\"4\"junk\n", sep);
                CHECK(readMeasurement(path, brokenFirst + paste8, error).empty() &&
                      error.starts_with("Line 3: Unexpected text after quoted cell (block: First)"));
                // Apparent records *after* a lexical failure cannot contest a
                // closed acquisition that was independently proven before it.
                for (const auto& broken :
                     {records("Comment|\"bad\"junk\n", sep), records("\"tag\"|foreign\n", other)}) {
                    const auto cut = readMeasurement(
                        path, first4 + records("SetupTitle|Later\n", sep) + broken + paste8, error);
                    CHECK(!error.empty() && cut.size() == 1 && cut[0].name == "First" &&
                          *cut[0].get(Role::ID) == Vector<double>{4e-12});
                    CHECK(readMeasurement(path, first4 + broken + paste8, error).empty() && !error.empty());
                }
            }
            for (bool tagged : {false, true})
                for (bool pastedTags : {false, true}) {
                    const auto real = tagged ? first4 : records("V|ID [pA]\n0|4\n", sep);
                    const auto paste = pastedTags ? paste8 : records("V|ID [pA]\n0|8\n", other);
                    const Text note =
                        Text("Comment") + sep + "\"copied \"\"old\"\"\n" + paste + "Comment" + other + "end\"\n";
                    for (bool before : {true, false}) {
                        if (!tagged && !before) continue; // Flat data runs to EOF.
                        const auto runs =
                            readMeasurement(path, prose + (before ? note + real : real + note), error);
                        CHECK(error.empty() && runs.size() == 1 &&
                              *runs[0].get(Role::ID) == Vector<double>{4e-12});
                    }
                    for (const auto& invalid : {note, Text("Comment") + sep + "\"open\n" + paste})
                        CHECK(readMeasurement(path, prose + invalid, error).empty() && !error.empty());
                }
        }
    // Both interpretations have two real measurement labels. Don't break the
    // tie with sample counts (or a malformed suffix); the explicit format wins.
    const Text ambiguous = "V,ID,aux\tV\tID\r\n1,4,aux\t2\t8\r\n";
    CHECK(readMeasurement("mixed.dat", ambiguous, error).empty() && error.starts_with("Ambiguous delimiter"));
    for (auto suffix : {"2,\"bad\"junk\t2\t8\n", "2,4,aux\t2\t\"bad\"junk\n"})
        CHECK(readMeasurement("mixed.dat", ambiguous + suffix, error).empty() && !error.empty());
    // Same competing headers, but only one interpretation has measured values.
    const auto single = readMeasurement("one.txt", "V,ID,aux\tV\tID\n1,4,aux\tn/a\tn/a\n", error);
    CHECK(error.empty() && single.size() == 1 && *single[0].get(Role::ID) == Vector<double>{4});
    for (auto ext : {"csv", "tsv"}) {
        const auto runs = readMeasurement(Text("mixed.") + ext, ambiguous, error);
        CHECK(error.empty() && runs.size() == 1 && runs[0].get(Role::ID)->front() == (Text(ext) == "csv" ? 4 : 8));
    }
    auto mixedHeaders = readMeasurement(
        "headers.csv", "SetupTitle,Run\nDataName,VG,ID [kg]\nDataValue,1,2\nDataName,VG,ID\nDataValue,2,3", error);
    CHECK(error.empty() && mixedHeaders.size() == 2 && std::isnan(mixedHeaders[0].get(Role::ID)->at(0)));
    CHECK(mixedHeaders[0].diagnostics.size() == 1 &&
          mixedHeaders[0].diagnostics[0] == "Unsupported unit in column ID [kg]");
    CHECK(mixedHeaders[1].get(Role::ID)->at(0) == 3);
    const auto repeated =
        readMeasurement("multi.csv",
                        "SetupTitle,Run\nSetupParameters,L [nm],5000\nSetupParameters,Frequency,4,kHz\n"
                        "SetupParameters,Area [mm²],2\nSetupParameters,C_i [pF/mm²],123\n"
                        "Measurement.Bias,VDS,250mV\nDataName,VD,ID\nDataValue,2,1\nDataName,VD,ID\nDataValue,3,1",
                        error);
    CHECK(repeated[0].meta.at("L_um") == "5" && !repeated[0].meta.contains("frequency_Hz") &&
          !repeated[0].meta.contains("area_cm2"));
    double ci;
    CHECK(parseNumber(repeated[0].meta.at("Ci"), ci) && std::abs(ci - 12.3) < 1e-12);
    CHECK(repeated[1].meta.at("VDS") == "0.25" && repeated[0].name != repeated[1].name);
    // Parsing the magnitudes first would put these two endpoints two ULPs apart.
    const auto setup =
        readMeasurement("units.csv",
                        "Measurement.Primary.Start [mV],-10.0088\nMeasurement.Primary.Stop,-10008.8,µV\n"
                        "Measurement.Bias,VDS,-1.00088E-2 V\nDataName,VG,ID\nDataValue,1,2",
                        error);
    CHECK(error.empty() && setup.size() == 1);
    for (auto field : {"primary_start", "primary_stop", "VDS"}) CHECK(setup[0].meta.at(field) == "-0.0100088");
    // Exercise both scalar layouts in ordinary preambles and Setup/List sheets.
    for (auto ext : {"csv", "tsv", "txt", "xlsx-text", "xlsx-number", "xlsx-flat"}) {
        const bool bookFormat = std::string_view(ext).starts_with("xlsx");
        auto bias = [&](Vector<Text> row, size_t magnitude, const Text& field, const Text& expected,
                        std::string_view problem = {}, bool recovered = false) {
            Vector<Sweep> parsed;
            if (bookFormat) {
                Vector<Cell> cells(row.begin(), row.end());
                double x;
                if (std::string_view(ext) == "xlsx-number" && magnitude < row.size() &&
                    parseNumber(row[magnitude], x))
                    cells[magnitude] = x;
                const Vector<Sheet> sheets =
                    std::string_view(ext) == "xlsx-flat"
                        ? Vector<Sheet>{{"Trace", {cells, {"VG", "ID"}, {1., 2.}}}}
                        : Vector<Sheet>{{"Setup", {cells}}, {"List", {{"VG", "ID"}, {1., 2.}}}};
                parsed = readMeasurement("test.xlsx", writeWorkbook(sheets, error), error);
            } else {
                const char sep = std::string_view(ext) == "csv" ? ',' : '\t';
                Text data = row[0];
                for (size_t i = 1; i < row.size(); ++i) data += sep + row[i];
                parsed = readMeasurement(Text("test.") + ext, data + "\nVG" + sep + "ID\n1" + sep + "2", error);
            }
            CHECK(error.empty() && parsed.size() == 1);
            const auto& s = parsed.at(0);
            CHECK(s.get(Role::ID) && s.get(Role::ID)->at(0) == 2.);
            if (problem.empty())
                CHECK(s.diagnostics.empty() && s.meta.at(field) == expected);
            else if (recovered) {
                CHECK(!s.meta.contains(field) && s.diagnostics.size() == 1 &&
                      s.diagnostics[0] == field + ": Invalid voltage magnitude ''; using measured column only.");
            } else {
                double x;
                CHECK(s.meta.contains(field) && !parseNumber(s.meta.at(field), x) && s.diagnostics.size() == 1 &&
                      s.diagnostics[0].find(problem) != Text::npos);
            }
        };
        bias({"Measurement.Bias", "VDS", "51", "mV", ""}, 2, "VDS", "0.051");
        bias({"Measurement.Bias [µV]", "VGS [μV]", "-51000 µV", "uV"}, 2, "VGS", "-0.051");
        bias({"Measurement.Bias", "VGS (mV)", "-51", ""}, 2, "VGS", "-0.051");
        bias({"Measurement.Bias", "VD", "-0.051", "V"}, 2, "VDS", "-0.051");
        bias({"VDS", "0.051", "V"}, 1, "VDS", "0.051");
        bias({"Measurement.Bias", "VG", "3", ""}, 2, "VGS", "3");
        bias({"FixedVDS", "2", "17"}, 1, "VDS", "2"); // Numeric columns aren't units.
        bias({"TestParameter", "Measurement.Bias.VD", "-51", "mV"}, 2, "VDS", "-0.051");
        bias({"Measurement.Bias", "VDS"}, 2, "VDS", "", "magnitude");
        bias({"Measurement.Bias", "VD", ""}, 2, "VDS", "", "magnitude");
        bias({"TestParameter", "FixedVDS"}, 2, "VDS", "", "magnitude");
        bias({"VDS", "   "}, 1, "VDS", "", "magnitude");
        bias({"Measurement.Bias", "VD", "", "51", "V"}, 2, "VDS", "", "magnitude");
        bias({"Measurement.Bias", "VD", "V"}, 2, "VDS", "", "magnitude");
        for (Text token : {"", "   ", "V", "mV", "μV"}) {
            bias({"Measurement.Bias", "VGS", token}, 2, "VGS", "", "magnitude", true);
            bias({"Measurement.Bias", "VDS", token}, 2, "VDS", "", "no measured column");
        }
        bias({"VDS", "V"}, 1, "VDS", "", "no measured column");
        bias({"V_GS", "V", ""}, 1, "VGS", "", "magnitude", true);
        bias({"VD [µV]", " ", "", "μV", ""}, 1, "VDS", "", "no measured column");
        bias({"VGS", "-51", "", "mV", ""}, 1, "VGS", "-0.051");
        bias({"Measurement.Bias.VG", "V", "V"}, 1, "VGS", "", "magnitude", true);
        bias({"Measurement.Bias", "VGS"}, 2, "VGS", "", "magnitude", true);
        bias({"FixedVGS", "", "mV"}, 1, "VGS", "", "magnitude", true);
        bias({"FixedVGS [V]", "mV"}, 1, "VGS", "", "Conflicting voltage units");
        bias({"FixedVGS [A]"}, 1, "VGS", "", "Unsupported voltage unit");
        bias({"FixedVGS", "", "mA"}, 1, "VGS", "", "Unsupported voltage unit");
        bias({"FixedVGS", "missing"}, 1, "VGS", "", "Invalid voltage magnitude");
        // The magnitude slot establishes a declaration before trailing cells are read.
        for (Text alias :
             {"VG", "V_GS", "FixedVGS", "Measurement.Bias.VG", "VD", "V_DS", "FixedVDS", "Measurement.Bias.VDS"}) {
            const Text field = alias.find('G') != Text::npos ? "VGS" : "VDS";
            for (Text token : {"ID", "VG", "VD", "IG", "IS", "C", "G", "F"}) {
                bias({alias, "51", "V", token}, 1, field, "", "Unsupported voltage unit '" + token + "'");
                bias({alias, "-5.1e1 mV", token, "mV"}, 1, field, "", "Unsupported voltage unit '" + token + "'");
            }
        }
        bias({"Cox [µF/cm²]", ".04"}, 1, "Ci", "40");
        bias({"Ci [F/cm²]", "4e-8"}, 1, "Ci", "40");
        bias({"FixedVDS", "51", "mA"}, 1, "VDS", "", "mA");
        bias({"Measurement.Bias", "VD [mA]", "51", "mV"}, 2, "VDS", "", "mA");
        bias({"Measurement.Bias [V]", "VD", "51 mV"}, 2, "VDS", "", "Conflicting");
        bias({"Measurement.Bias", "VG", "51mV", "V"}, 2, "VGS", "", "Conflicting");
        bias({"Measurement.Bias [mV", "VD", "51"}, 2, "VDS", "", "Unclosed");
    }
    // Other scalar setup fields share header discovery, not the bias validator.
    for (auto tag : {"Measurement.Primary.Start", "VGS_step", "Width", "Ci"}) {
        for (Text slot : {"+5.1e1", "NA", ""}) {
            const auto runs =
                readMeasurement("cap.csv", Text(tag) + "," + slot + ",V,C\nIndex,Time,V,ID [pA]\n0,10,1,4", error);
            CHECK(error.empty() && runs.size() == 1 && runs[0].get(Role::ID) &&
                  *runs[0].get(Role::ID) == Vector<double>{4e-12});
        }
    }
    // Ancillary columns may also name setup metadata. Samples need not start with a number.
    for (Text prefix : {"Timestamp", "Date/Time", "Measurement Time [s]", "Integration Time", "Date,Time",
                        "Sample Index", "Elapsed Time [s]"}) {
        const Text header = prefix + ",V,ID [pA]";
        const Text sample = prefix == "Date,Time" ? "2026-01-01,10:00,1,4" : "10:00,1,4";
        for (bool named : {false, true}) {
            Text data = named ? "SetupTitle,Cap\n" : "";
            data += "Date/Time,2026-01-01 09:00\nMeasurement.Primary.Start,NA,V,C\n";
            data += named ? "DataName," + header + "\nDataValue," + sample : header + "\n" + sample;
            const auto runs = readMeasurement("cap.csv", data, error);
            CHECK(error.empty() && runs.size() == 1 && runs[0].meta.at("timestamp") == "2026-01-01 09:00");
            CHECK(runs[0].get(Role::ID) && *runs[0].get(Role::ID) == Vector<double>{4e-12} &&
                  runs[0].diagnostics.size() == 1 &&
                  runs[0].diagnostics.front().find("voltage unit") != Text::npos);
        }
    }
    // Aliases within one Setup/List pair describe the same hold. A fresh pair is independent.
    for (double repeat : {.051, std::nextafter(.051, 1.)})
        for (bool reverse : {false, true}) {
            Vector<Cell> a = {"Measurement.Bias", "VD", 51., "mV"}, b = {"VDS", repeat, "V"};
            if (reverse) std::swap(a, b);
            auto runs = readMeasurement("pair.xlsx",
                                        writeWorkbook({{"Setup", {a, b}},
                                                       {"List", {a, {"VG", "ID"}, {1., 2.}}},
                                                       {"Setup(2)", {{"VDS", 3.}}},
                                                       {"List(2)", {{"VG", "ID"}, {1., 2.}}}},
                                                      error),
                                        error);
            double volts;
            CHECK(error.empty() && runs.size() == 2 && runs[1].diagnostics.empty() &&
                  runs[1].meta.at("VDS") == "3");
            if (repeat == .051)
                CHECK(runs[0].meta.at("VDS") == "0.051" && runs[0].diagnostics.empty());
            else
                CHECK(!parseNumber(runs[0].meta.at("VDS"), volts) && runs[0].diagnostics.size() == 1);
        }
    const auto mapped = readMeasurement(
        "pairs.xlsx",
        writeWorkbook({{" sEtUp (A) ", {{"Channel.VName", "VD [mV]"}, {"Measurement.Bias.Source", 51.}}},
                       {"liST(a)", {{"VG", "ID"}, {1., 2.}}}},
                      error),
        error);
    CHECK(error.empty() && mapped.size() == 1 && mapped[0].name == "liST(a)" &&
          mapped[0].meta.at("VDS") == "0.051");
    // The malformed hold can appear anywhere among equivalent values. Only that role is poisoned.
    for (size_t pos : {0, 1, 2}) {
        Grid declarations = {{"VG", 51., "mV"}, {"FixedVGS", .051}};
        declarations.insert(declarations.begin() + pos, Vector<Cell>{"Measurement.Bias", "GateVoltage"});
        declarations.push_back({"VD", 2.});
        auto runs = readMeasurement(
            "order.xlsx", writeWorkbook({{"Setup", declarations}, {"List", {{"VD", "ID"}, {1., 2.}}}}, error),
            error);
        CHECK(error.empty() && runs.size() == 1 && runs[0].diagnostics.size() == 1 &&
              runs[0].meta.at("VGS") == Sweep::conflictingBias && runs[0].meta.at("VDS") == "2");
    }
    const auto ancillary = readMeasurement("notes.csv",
                                           "SetupTitle,Test\nMeasurement.Bias,Temperature\n"
                                           "Comment,VDS\nMeasurement.Bias\nDataName,VG,ID\nDataValue,1,2",
                                           error);
    CHECK(error.empty() && ancillary.size() == 1 && ancillary[0].diagnostics.empty() &&
          !ancillary[0].meta.contains("VDS") && !ancillary[0].meta.contains("VGS"));
    const auto scoped = readMeasurement(
        "packed.csv",
        "SetupTitle,Packed\nVGS,3\nVDS,.051\nFixedVDS,51\nVDS,.051\nDataName,VG,ID\nDataValue,1,2\n"
        "DataName,VD,ID\nDataValue,.1,2\nVD,7\nDataName,VG,ID\nDataValue,1,2\n"
        "SetupTitle,Next\nDataName,VG,ID\nDataValue,1,2",
        error);
    CHECK(error.empty() && scoped.size() == 4);
    CHECK(scoped[0].diagnostics.size() == 1 && scoped[0].meta.at("VDS") == Sweep::conflictingBias);
    CHECK(scoped[1].diagnostics.size() == 1 && !scoped[1].meta.contains("VDS"));
    CHECK(scoped[2].diagnostics.empty() && scoped[2].meta.at("VDS") == "7" && scoped[2].meta.at("VGS") == "3");
    CHECK(scoped[3].diagnostics.empty() && !scoped[3].meta.contains("VGS") && !scoped[3].meta.contains("VDS"));
    // List nominals are positional, not another source of last-row wins.
    for (bool reverse : {false, true}) {
        Text lists = reverse ? "Measurement.Bias.Source,200,50 mV\nMeasurement.Bias.Source,200,0.051\n"
                             : "Measurement.Bias.Source,200,0.051\nMeasurement.Bias.Source,200,50 mV\n";
        const auto maps =
            readMeasurement("mapped.csv",
                            "SetupTitle,Run\nChannel.VName,VG,VD\n" + lists +
                                "DataName,VG,ID\nDataValue,1,2\nDataName,VG,VD,ID\nDataValue,1,.051,2\n"
                                "Measurement.Bias.Source,200,3\nDataName,VG,ID\nDataValue,1,2",
                            error);
        CHECK(error.empty() && maps.size() == 3 && maps[0].meta.at("VGS") == "200" &&
              maps[0].meta.at("VDS") == Sweep::conflictingBias && maps[0].diagnostics.size() == 1);
        CHECK(!maps[1].meta.contains("VDS") && maps[1].diagnostics.size() == 1 && maps[2].meta.at("VDS") == "3" &&
              maps[2].meta.contains("VDS_from_channels") && maps[2].diagnostics.empty());
    }
    const auto invalidGate = readMeasurement(
        "gate.csv",
        "SetupTitle,Test\nChannel.VName,VG\nMeasurement.Bias.Source,9\nMeasurement.Bias,VGS,51,mA\n"
        "DataName,VD,ID\nDataValue,1,2",
        error);
    double gate;
    CHECK(!parseNumber(invalidGate.at(0).meta.at("VGS"), gate) && !invalidGate[0].diagnostics.empty());
    // A bare voltage unit is also a column name. Keep it when another column
    // identifies a header, or DataName explicitly requests one.
    for (auto header : {"V,ID", "VG,ID", "VD,ID", "VDS,V,ID", "VDS,V [V]", "VD,Info,ID"}) {
        const auto parsed = readMeasurement("columns.csv", Text(header) + "\n1,2,3", error);
        CHECK(error.empty() && parsed.size() == 1 && parsed[0].columns.size() >= 2 &&
              parsed[0].columns[1].values == Vector<double>{std::string_view(header) == "VD,Info,ID" ? 3. : 2.});
    }
    CHECK(readMeasurement("dup.csv", "VG,V,ID\n1,2,3", error).empty() && error.find("Ambiguous") != Text::npos);
    for (size_t skipped : {199u, 200u}) {
        const auto flat = readMeasurement("limit.csv", Text(skipped, '\n') + "VG,ID [mA]\n1,2", error);
        CHECK((flat.size() == 1) == (skipped == 199));
        Grid gridAtLimit(skipped);
        gridAtLimit.push_back({"VG", "ID [mA]"});
        gridAtLimit.push_back({1., 2.});
        const auto bytesAtLimit = writeWorkbook({{"Limit", gridAtLimit}}, error);
        const auto sheetAtLimit = readMeasurement("limit.xlsx", bytesAtLimit, error);
        CHECK(error.empty() && sheetAtLimit.size() == 1);
        if (skipped == 199)
            CHECK(flat.front().get(Role::ID)->at(0) == .002 && sheetAtLimit.front().get(Role::ID)->at(0) == .002);
        else
            CHECK(sheetAtLimit.front().columns.empty() && !sheetAtLimit.front().diagnostics.empty());
    }
    const auto explicitPair = readMeasurement("named.csv", "SetupTitle,A\nDataName,VDS,V\nDataValue,1,2", error);
    CHECK(error.empty() && explicitPair.size() == 1 && explicitPair[0].get(Role::VG)->at(0) == 2.);
    // Without DataName this is also a scalar VD=17 with malformed units.
    CHECK(readMeasurement("columns.csv", "VD,17,ID,V\n3,0,5,2", error).empty() &&
          error.find("No measurement header") != error.npos);
    const auto numericHeader =
        readMeasurement("named.csv", "SetupTitle,A\nDataName,VD,17,ID,V\nDataValue,3,0,5,2", error);
    CHECK(error.empty() && numericHeader[0].get(Role::VD)->at(0) == 3. &&
          numericHeader[0].get(Role::VG)->at(0) == 2. && numericHeader[0].get(Role::ID)->at(0) == 5.);
    CHECK(channelLengthFromPath("data/2025/run/sample.csv") != 2025);
    CHECK(channelLengthFromPath("waferA/3/IdVg.csv", true) == 3);
    CHECK(channelLengthFromPath("waferA/L50/3/IdVg.csv", true) == 50);
    CHECK(channelLengthFromPath("L_2.5") == 2.5 && channelLengthFromPath("sample-L=1.5.csv") == 1.5);

    const auto precise = std::nextafter(1.0, 2.0);
    px::Vector<Sheet> book = {
        {"List(2)", {{"vg", "abs_id", "abs_is"}, {1., precise, -2.}, {2., {}, -3.}}},
        {"Setup(2)", {{"Measurement.Bias.Source", 0.5, 0., "0"}, {"Channel.VName", "vd", "vs", "vg"}}},
        {"Another & run", {{"VD", "ID"}, {1000., 2e-10}}},
        {"Broken", {{"Vg", "gatev", "Id"}, {1., 2., 3.}}},
        {"Notes", {{"Operator notes"}, {"Repeated after settling."}}}};
    CHECK(writeWorkbook({{"X", {{missing}}}}, error).empty() && error == "non-finite number");
    const Grid repeatedCells{{0., " a ", 1., {}}, {-0., " a ", {}, {}}, {0., " a ", 1., {}}};
    auto encoded = writeWorkbook({{"Repeated", repeatedCells}}, error);
    CHECK(error.empty());
    const auto decoded = readWorkbook(encoded, error);
    CHECK(error.empty() && decoded.at(0).rows == repeatedCells);
    CHECK(std::signbit(std::get<double>(decoded.at(0).rows[1][0])));
    CHECK(writeCsv(repeatedCells, error) == "0, a ,1,\r\n-0, a ,,\r\n0, a ,1,\r\n");
    CHECK(writeWorkbook({{"Cell text", {{Text("caf\xe9")}}}}, error).empty() &&
          error == "invalid Unicode sequence");
    CHECK(readMeasurement("latin.csv", "SetupTitle,caf\xe9\nDataName,VG,ID\nDataValue,1,2\n", error).empty() &&
          error == "Line 1: invalid Unicode sequence");
    auto xlsx = writeWorkbook(book, error);
    auto roundTrip = readWorkbook(xlsx, error);
    CHECK(roundTrip.at(0).rows == book[0].rows && roundTrip.at(2).name == "Another & run");
    const Grid mixed = {{Cell{}, px::Text{}, px::Text("0003.5000"), 3.5, Cell{}}, {Cell{}}, {}};
    CHECK(readWorkbook(writeWorkbook({{"Cell types", mixed}}, error), error).at(0).rows == mixed);
    auto sheets = readMeasurement("group/10/file.XLSX", xlsx, error);
    CHECK(sheets.size() == 3 && sheets[0].meta.at("VDS") == "0.5" && !sheets[0].meta.contains("L_um"));
    CHECK(sheets[0].get(Role::ID)->at(0) == precise && sheets[0].diagnostics.size() == 1);
    CHECK(sheets[1].get(Role::VD)->at(0) == 1000 &&
          sheets[2].diagnostics.at(0).find("Ambiguous") != px::Text::npos);

    // Supply numeric <v> lexemes directly: a workbook writer can round the test inputs.
    auto decimals = readZip(writeWorkbook({{"List", {}}, {"Setup", {}}}, error), error);
    decimals.at("xl/worksheets/sheet1.xml") =
        "<worksheet><sheetData>"
        "<row><c t='str'><v>VGS_step</v></c><c><v>-5.100000000000001E+4</v></c><c t='str'><v>μV</v></c></row>"
        "<row><c t='str'><v>VG [mV]</v></c><c t='str'><v>ID</v></c></row>"
        "<row><c><v>51.00000000000001</v></c><c><f>1+1</f><v>2</v></c></row></sheetData></worksheet>";
    decimals.at("xl/worksheets/sheet2.xml") =
        "<worksheet><sheetData>"
        "<row><c t='str'><v>Measurement.Primary.Start [V]</v></c><c t='n'><v>0.05100000000000001</v></c></row>"
        "<row><c t='str'><v>Measurement.Primary.Stop</v></c><c><v>51.00000000000001</v></c><c "
        "t='str'><v>mV</v></c></row>"
        "<row><c t='str'><v>Measurement.Bias</v></c><c t='str'><v>VDS</v></c><c><v>+51.00000000000001</v></c><c "
        "t='str'><v>mV</v></c></row>"
        "<row><c t='str'><v>FixedVGS [mV]</v></c><c><v>51.000000000000004</v></c></row></sheetData></worksheet>";
    // Omitted C: a numeric value stored in D is not the missing magnitude.
    auto sparse = decimals;
    sparse.at("xl/worksheets/sheet2.xml") =
        "<worksheet><sheetData>"
        "<row><c t='str'><v>Measurement.Bias</v></c><c t='str'><v>VD</v></c><c r='D1'><v>51</v></c></row>"
        "</sheetData></worksheet>";
    auto sparseSweep = readMeasurement("sparse.xlsx", writeZip(sparse, error), error);
    CHECK(error.empty() && sparseSweep.size() == 1 && sparseSweep[0].diagnostics.size() == 1 &&
          sparseSweep[0].meta.at("VDS").find("Invalid voltage magnitude") != Text::npos);
    auto decimalBook = writeZip(decimals, error);
    auto decimalSweep = readMeasurement("endpoints.xlsx", decimalBook, error);
    CHECK(error.empty() && decimalSweep.size() == 1);
    const auto& meta = decimalSweep.at(0).meta;
    const double held = 0.05100000000000001;
    for (auto field : {"primary_start", "primary_stop", "VDS"}) CHECK(meta.at(field) == number(held));
    CHECK(meta.at("VGS_step") == number(-held));
    CHECK(meta.at("VGS") == number(std::nextafter(held, 0.)));
    CHECK(decimalSweep[0].get(Role::VG)->at(0) == held && decimalSweep[0].get(Role::ID)->at(0) == 2.);
    CHECK(std::get<double>(readWorkbook(decimalBook, error).at(1).rows.at(1).at(1)) == 51.00000000000001);

    for (auto header : {"ID [A/µm]", "VG", "DrainI_1mV"}) {
        auto bytes = writeWorkbook({{"Notes", {{"VG", header}, {1., 2.}}}}, error);
        auto rejected = readMeasurement("run.xlsx", bytes, error);
        CHECK(error.empty() && rejected.size() == 1 && !rejected[0].diagnostics.empty());
        if (std::string_view(header) == "ID [A/µm]")
            CHECK(std::isnan(rejected[0].get(Role::ID)->front()));
        else
            CHECK(rejected[0].columns.empty());
    }

    // Workbook relationship IDs and physical sheet names need not follow each other.
    files = readZip(xlsx, error);
    auto& rel = files.at("xl/_rels/workbook.xml.rels");
    std::string relationships(rel.data(), rel.size());
    auto sheetTarget = relationships.find("worksheets/sheet1.xml");
    auto closing = relationships.find("</Relationships>");
    CHECK(sheetTarget < closing && closing != relationships.npos);
    relationships.insert(closing, "<Relationship Id='labels' "
                                  "Type='http://schemas.openxmlformats.org/officeDocument/2006/relationships/"
                                  "sharedStrings' Target='sharedStrings.xml'/>");
    relationships.replace(sheetTarget, 21, "/xl/worksheets/nonsequential.xml");
    rel = relationships;
    files.emplace("xl/sharedStrings.xml",
                  "<sst><si><r><t>V</t></r><r><t>&#x67;</t></r></si><si><t>ID</t></si></sst>");
    files.emplace("xl/worksheets/nonsequential.xml",
                  "<worksheet><sheetData><row r='2'><c r='C2' t='s'><v>0</v></c><c r='D2' t='s'><v>1</v></c></row>"
                  "<row r='3'><c r='C3'><v>8</v></c><c r='D3'><v>1e-9</v></c></row></sheetData></worksheet>");
    sheets = readMeasurement("test.xlsx", writeZip(files, error), error);
    CHECK(sheets[0].get(Role::VG)->at(0) == 8 && sheets[0].get(Role::ID)->at(0) == 1e-9);
    for (auto bad : {"<row><c><row/></c></row>", "<row r='bad'/>", "<row><c r='A1' t='s'><v>2</v></c></row>"}) {
        files.at("xl/worksheets/nonsequential.xml") = bad;
        const auto malformed = writeZip(files, error);
        CHECK(readWorkbook(malformed, error).empty() && error == "Malformed workbook XML");
    }
}
