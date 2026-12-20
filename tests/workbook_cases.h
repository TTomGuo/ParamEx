#pragma once
// Tab-separated fixtures shared with import_contract.py. Each line gives the case, the expected
// current in µA (or blank/reject), an optional location and XML. By default XML replaces C9
// or, for S cases, the contents of sst. Strict and bare select the part namespace. Before and
// after place metadata around sheetData. Prefix and suffix surround the worksheet root.
inline constexpr char workbookCases[] = R"xml(
M1a	reject	<c r="C9" t="inlineStr"><is><t>8</t></is><is><t>.01</t></is></c>
M1b	reject	<c r="C9" t="n"><t>8</t><t>.01</t></c>
D1	reject	<c r="C9"><v/><v>8</v></c>
D2	reject	<c r="C9" t="inlineStr"><is/><is><t>8</t></is></c>
D3	reject	<c r="C9" t="inlineStr"><is><t/><t>8</t></is></c>
D4	reject	<c r="C9" t="inlineStr"><is><r><t/><t>8</t></r></is></c>
D5	reject	<c r="C9" t="inlineStr"><is><t>8</t><t>.01</t></is></c>
D6	reject	<c r="C9" t="inlineStr"><is><r><t>8</t><t>.01</t></r></is></c>
D7	reject	<c r="C9"><v>8</v><is><t>.01</t></is></c>
D8	reject	<c r="C9"><v>8</v><t>.01</t></c>
D9	reject	<c r="C9" t="inlineStr"><is><t>8</t></is><v/></c>
D10	reject	<c r="C9" t="inlineStr"><is/><v/></c>
D11	reject	<c r="C9" t="n"><v/><is/></c>
D12	reject	<c r="C9" t="inlineStr"><v>8</v></c>
D13	reject	<c r="C9" t="n"><is><t>8</t></is></c>
D14	reject	<c r="C9" t="s"><is><t>8</t></is></c>
D15	reject	<c r="C9" t="str"><is><t>8</t></is></c>
D16	reject	<c r="C9"><is><t>8</t></is></c>
D17	reject	<c r="C9" t="inlineStr"><is><r><t>8</t></r><t>.01</t></is></c>
D18	reject	<c r="C9" t="inlineStr"><is><r><r><t>8</t></r></r></is></c>
D19	reject	<c r="C9" t="inlineStr"><is><is><t>8</t></is></is></c>
D20	reject	<c r="C9"><v><v>8</v></v></c>
D21	reject	<c r="C9"><f><v>8</v></f></c>
D22	reject	<c r="C9" t="inlineStr"><is><r><v>8</v></r></is></c>
D23	reject	<c r="C9" t="inlineStr"><is><t>8<r/>.01</t></is></c>
D24	reject	<c r="C9"><v>8<t/>.01</v></c>
D25	reject	<c r="C9" t="inlineStr"><is><rPr><t>8</t></rPr></is></c>
D26	reject	<c r="C9" t="inlineStr"><is><r><t>8</t></r><r><r><t>.01</t></r></r></is></c>
D27	reject	<c r="C9" t="inlineStr"><x:is><x:t>8</x:t></x:is><is/></c>
D28	reject	<c r="C9"><x:v/> <v>8</v></c>
D29	reject	<c r="C9" t="inlineStr"><is><x:r><t>8</t><x:t>.01</x:t></x:r></is></c>
D30	reject	<c r="C9"><v>8</v><x:t>.01</x:t></c>
D31	reject	<c r="C9" t="inlineStr"><is><x:t/><t>8</t></is></c>
D32	reject	<c r="C9" t="inlineStr"><is><rPh sb="0" eb="1"><t/><t>9</t></rPh></is></c>
V1	8	<c r="C9" t="n"><v>8</v></c>
V2	8	<c r="C9"><v>8</v></c>
V3	8	<c r="C9"><f>4+4</f><v>8</v></c>
V4	8	<c r="C9" t="str"><f>"8"</f><v>8</v></c>
V5	8	<c r="C9" t="inlineStr"><is><t>8</t></is></c>
V6	8	<c r="C9" t="inlineStr"><is><t>8</t><rPh sb="0" eb="1"><t>9</t></rPh></is></c>
V7	8	<c r="C9" t="inlineStr"><is><r><t>8</t></r><rPh sb="0" eb="1"><t>9</t></rPh></is></c>
V8	8	<c r="C9" t="inlineStr"><is><r><rPr><b/></rPr><t>8</t></r></is></c>
V9	8	<c r="C9" t="inlineStr"><is><t>&#56;</t></is></c>
V10	8	<c r="C9" t="inlineStr"><is><t><!--prefix-->8</t></is></c>
V11	8	<c r="C9"><x:v>8</x:v></c>
V12	8	<c r="C9" t="inlineStr"><x:is><x:r><x:t>8</x:t></x:r><x:rPh sb="0" eb="1"><x:t>9</x:t></x:rPh></x:is></c>
V13	8.01	<c r="C9" t="inlineStr"><is><r><t>8</t></r><r><t>.01</t></r></is></c>
V14	8.01	<c r="C9" t="inlineStr"><is><t>8</t><r><t>.01</t></r></is></c>
V15	8.01	<c r="C9" t="inlineStr"><is><r><t>8</t></r><r><t>.01</t></r><rPh sb="0" eb="1"><t>9</t></rPh></is></c>
V16	8	<c r="C9" t="inlineStr"><is><r><t/></r><r><t>8</t></r></is></c>
B1	blank	<c r="C9"/>
B2	blank	<c r="C9"><v/></c>
B3	blank	<c r="C9" t="inlineStr"><is><t/></is></c>
B4	blank	<c r="C9" t="inlineStr"><is/></c>
X1	reject	<c r="C9" t="inlineStr"><is><r><t>8</t></r><r/></is></c>
X2	reject	<c r="C9" t="inlineStr"><is><r><t>8</t></r><r><r/></r></is></c>
X3	reject	<c r="C9" t="inlineStr"><is><r><t>8</t></r><rPh sb="0" eb="1"><t>9</t></rPh><r><t>.01</t></r></is></c>
X4	reject	<c r="C9" t="inlineStr"><is><rPh><t>9</t></rPh><r><t>8</t></r></is></c>
X5	reject	<c r="C9" t="inlineStr"><is><r><t>8</t><r/></r></is></c>
X6	8.01	<c r="C9" t="inlineStr"><is><r><t>8</t></r><x:r><x:t>.01</x:t></x:r></is></c>
X7	reject	<c r="C9" t="inlineStr"><is><r><t>8</t></r><z:r><z:t>.01</z:t></z:r></is></c>
X8	8	<c r="C9" t="n"><v>8</v><extLst><ext uri="urn:critic"><z:t>.01</z:t></ext></extLst></c>
X9	reject	<c r="C9" t="n"><v>8</v><r/></c>
X10	reject	<c r="C9" t="n"><v>8</v>.01</c>
S1	8	<si><t>8</t></si>
S2	8	<si><t>8</t><rPh sb="0" eb="1"><t>9</t></rPh></si>
S3	8.01	<si><r><t>8</t></r><r><t>.01</t></r></si>
S4	8.01	<si><r><t>8</t></r><r><t>.01</t></r><rPh sb="0" eb="1"><t>9</t></rPh></si>
S5	reject	<si><t>8</t><t>.01</t></si>
S6	reject	<si><r><t>8</t><t>.01</t></r></si>
S7	reject	<si><t>8</t></si><t>.01</t><si/>
S8	reject	<si><t>8</t><r><r><t>.01</t></r></r></si>
S9	reject	<si><t>8</t><ext><t>.01</t></ext></si>
S10	reject	<si><t>8</t><x:t>.01</x:t></si>
S11	reject	<si><r><t>8</t></r><t>.01</t></si>
S12	reject	<si><t/><t>8</t></si>
N1	8	<c r="C9" t="n"><v>8</v></c><c r="D9"/>
N2	8	<c r="C9" t="n"><v>8</v></c><c r="D9"><v/></c>
N3	8	<c r="C9" t="n"><v>8</v></c><c r="D9" t="inlineStr"><is><t/></is></c>
X11	8	<c r="C9" t="n"><v>8</v><extLst><ext uri="urn:critic"><z:note>ok</z:note></ext></extLst></c>
X12	8	<c r="C9" t="n"><v>8</v><extLst><ext uri="urn:critic"><z:v>ok</z:v></ext></extLst></c>
X13	reject	<c r="C9" t="inlineStr"><is><x:r><x:t>8</x:t></x:r><x:rPh sb="0" eb="1"><x:t>9</x:t></x:rPh><x:r><x:t>.01</x:t></x:r></is></c>
E1	8	<c r="C9" t="n"><v>8</v><extLst><ext uri="urn:critic"><z:is/></ext></extLst></c>
E2	8	<c r="C9" t="n"><v>8</v><extLst><ext uri="urn:critic"><z:meta><z:is>abc</z:is></z:meta></ext></extLst></c>
E3	8	<c r="C9" t="inlineStr"><is><t>8</t></is><extLst><ext uri="urn:critic"><z:t/></ext></extLst></c>
E4	8	<c r="C9" t="inlineStr"><is><t>8</t></is><extLst><ext uri="urn:critic"><z:meta><z:t>.01</z:t></z:meta></ext></extLst></c>
E5	8	<c r="C9" t="n"><v>8</v><extLst><ext uri="urn:critic"><z:meta><z:note>abc</z:note></z:meta></ext></extLst></c>
S13	8.01	<si><t>8</t><r><t>.01</t></r></si>
S14	reject	<si><r/></si>
S15	reject	<si><rPh><t>9</t></rPh><r><t>8</t></r></si>
S16	reject	<si><t>8</t><z:r><z:t>.01</z:t></z:r></si>
S17	reject	<si><t>8</t><x:extLst><ext uri="urn:critic"><z:t>.01</z:t></ext></x:extLst></si>
S18	8	<si><t>8</t></si><extLst><ext uri="urn:critic"><z:meta><si><t>.01</t></si></z:meta></ext></extLst>
S19	reject	<si><t>8</t></si><v>.01</v>
S20	reject	<si><r><rPr><t>8</t></rPr><t>8</t></r></si>
S21	8	<x:si><x:r><x:rPr><x:b/></x:rPr><x:t>8</x:t></x:r><x:phoneticPr fontId="0"/></x:si>
S22	reject	<si><t>8</t><phoneticPr fontId="0"/><rPh><t>9</t></rPh></si>
S23	reject	<si><t>8</t></si><si><t>.01</t><t>9</t></si>
S24	reject	<t>8</t><si><t>8</t></si>
P1	reject	<c r="C9" t="inlineStr"><is><r><t>8</t><rPr/></r></is></c>
P2	reject	<c r="C9" t="inlineStr"><is><r><rPr/><rPr/><t>8</t></r></is></c>
P3	reject	<c r="C9" t="inlineStr"><is><r><rPr/></r></is></c>
P4	reject	<c r="C9" t="inlineStr"><is><t>8</t><phoneticPr fontId="0"/><r><t>.01</t></r></is></c>
P5	reject	<c r="C9" t="inlineStr"><is><t>8</t><phoneticPr fontId="0"/><phoneticPr fontId="0"/></is></c>
P6	reject	<c r="C9" t="inlineStr"><is><t>8</t><rPh sb="0" eb="1"/></is></c>
P7	8	<c r="C9" t="inlineStr"><is><t>8</t><rPh sb="0" eb="1"><t>.01</t></rPh><phoneticPr fontId="0"/></is></c>
P8	reject	<c r="C9" t="inlineStr"><is><t>8</t>.01</is></c>
P9	reject	<c r="C9"><v>8</v></c><t>.01</t>
P10	reject	<c r="C9"><v>8</v></c><v>.01</v>
Z1	reject	<c r="C9" t="inlineStr"><is><x:r xmlns:x="urn:critic"><x:t>8</x:t></x:r></is></c>
Z2	8	<c r="C9"><z:v xmlns:z="http://schemas.openxmlformats.org/spreadsheetml/2006/main">8</z:v></c>
Z3	reject	<c r="C9"><v xmlns="">8</v></c>
Z4	reject	<c r="C9"><v>8</v><z:extLst><z:t>.01</z:t></z:extLst></c>
Z5	8	<c r="C9"><v>8</v><x:extLst><ext uri="urn:critic"><z:meta><c><v>9</v></c></z:meta></ext></x:extLst></c>
Z6	reject	<c r="C9"><v>8</v><extLst><ext uri="urn:critic"><z:meta></z:t></ext></extLst></c>
Z7	8	<c r="C9"><v>8</v></c><extLst><ext uri="urn:critic"><z:r><c r="D9"><v>9</v></c></z:r></ext></extLst>
Z8	reject	<c r="C9"><q:v>8</q:v></c>
Z9	reject	<c r="C9"><v>8<extLst/>.01</v></c>
Z10	reject	<c r="C9"><v>8</v><extLst><ext uri="urn:critic"><q:v>9</q:v></ext></extLst></c>
Z11	reject	<c r="C9" t="inlineStr"><is><t>8</t><extLst><ext uri="urn:critic"><z:t>.01</z:t></ext></extLst></is></c>
Z12	reject	<c r="C9"><v>8</v><extLst><ext uri="urn:critic"><z:t>&unknown;</z:t></ext></extLst></c>
Z13	8	<c r="C9" t="inlineStr"><is><r><rPr><b xmlns:x="urn:other"/></rPr><x:t>8</x:t></r></is></c>
Z14	reject	<c r="C9"><z:v>8</z:v></c>
Z15	reject	<c r="C9" t="inlineStr"><is><t>8</t><z:t>.01</z:t></is></c>
Z16	reject	<c r="C9" t="inlineStr"><is><t>8</t><r xmlns="urn:critic"><t>.01</t></r></is></c>
Z17	8	<c r="C9" z:t="inlineStr" t="n"><v>8</v></c>
Z18	8	<c r="C9"><v>8</v><extLst><ext uri="urn:test"><z:v><![CDATA[</extLst><v>.01</v>]]></z:v></ext></extLst></c>
Z19	reject	<c r="C9"><v>8</v><extLst><ext uri="urn:test"><z:v>&#1;</z:v></ext></extLst></c>
Z20	reject	<c r="C9"><v>8</v><extLst><ext uri="urn:test"><z:v z:p="1" q:p="2" xmlns:q="urn:critic"/></ext></extLst></c>
Z21	reject	<c r="C9"><v>8</v><extLst><ext uri="urn:test"><z:v>8</v></ext></extLst></c>
Z22	reject	<c r="C9"><v>8</v><extLst><ext uri="urn:test"><?xml version="1.0"?></ext></extLst></c>
Z23	reject	<c r="C9"><v>8</v><![CDATA[.01]]></c>
Z24	8	<c r="C9"><v>8</v><extLst><ext uri="urn:test"><z:v xmlns:x="urn:test"><x:extLst><x:v>.01</x:v></x:extLst></z:v></ext></extLst></c><x:c r="D9"/>
Z25	reject	<c r="C9"><v>8</v><extLst><ext uri="urn:test"><z:v/></ext></extLst><v>.01</v></c>
S25	8	<si><t><![CDATA[8]]></t></si>
S26	reject	<si><t>8</t><rPh><t>1</t></rPh><t>.01</t></si>
S27	reject	<si><r><t>8</t><rPr/></r></si>
S28	8	<si><t>8</t><rPh sb="0" eb="1"><t>0</t></rPh><rPh sb="0" eb="1"><t>1</t></rPh><phoneticPr fontId="0"/></si>
S29	reject	<si><t>8</t><z:extLst><z:t>.01</z:t></z:extLst></si>
S30	reject	<si><t>8</t>.01</si>
A1	8	after	<autoFilter ref="A1:C9"><extLst><ext uri="urn:critic"><z:meta><x:t>.01</x:t></z:meta></ext></extLst></autoFilter>
A2	8	after	<autoFilter ref="A1:C9"><extLst><ext uri="urn:critic"><z:meta><x:v>.01</x:v></z:meta></ext></extLst></autoFilter>
A3	8	after	<autoFilter ref="A1:C9"><extLst><ext uri="urn:critic"><z:meta><z:v>.01</z:v></z:meta></ext></extLst></autoFilter>
A4	8	after	<autoFilter ref="A1:C9"><extLst><ext uri="urn:critic"><z:meta><x:c r="D9"><x:v>9</x:v></x:c></z:meta></ext></extLst></autoFilter>
A5	8	after	<autoFilter ref="A1:C9"><extLst><ext uri="urn:critic"><z:meta><x:f>4+4</x:f></z:meta></ext></extLst></autoFilter>
A6	8	after	<autoFilter ref="A1:C9"><extLst><ext uri="urn:critic"><z:meta><x:r><x:t>label</x:t></x:r></z:meta></ext></extLst></autoFilter>
A7	reject	after	<autoFilter ref="A1:C9"><extLst><ext uri="urn:critic"><z:meta><x:v>.01</x:t></z:meta></ext></extLst></autoFilter>
A8	8	after	<autoFilter ref="A1:C9"><filterColumn colId="0"><extLst><ext uri="urn:critic"><z:meta><x:c r="D9"><x:v>9</x:v></x:c></z:meta></ext></extLst></filterColumn></autoFilter>
A9	8	before	<sheetViews><sheetView workbookViewId="0"><extLst><ext uri="urn:critic"><z:meta><x:f>4+4</x:f></z:meta></ext></extLst></sheetView></sheetViews>
A10	8	after	<conditionalFormatting sqref="C9"><x:extLst><ext uri="urn:test"><z:t xmlns:z="http://purl.oclc.org/ooxml/spreadsheetml/main">.01</z:t></ext></x:extLst></conditionalFormatting>
A11	reject	after	<dataValidations><extLst><ext uri="urn:test"><z:note>&unknown;</z:note></ext></extLst></dataValidations>
I1	reject	<c r="C9" t="inlineStr"><is><r><t>8</t></r><x:r xmlns:x="http://purl.oclc.org/ooxml/spreadsheetml/main"><x:t>.01</x:t></x:r></is></c>
S31	reject	<si><r><t>8</t></r><x:r xmlns:x="http://purl.oclc.org/ooxml/spreadsheetml/main"><x:t>.01</x:t></x:r></si>
I2	reject	strict	<c r="C9" t="inlineStr"><is><r><t>8</t></r><x:r xmlns:x="http://schemas.openxmlformats.org/spreadsheetml/2006/main"><x:t>.01</x:t></x:r></is></c>
S32	reject	strict	<si><r><t>8</t></r><x:r xmlns:x="http://schemas.openxmlformats.org/spreadsheetml/2006/main"><x:t>.01</x:t></x:r></si>
I3	8.01	strict	<c r="C9" t="inlineStr"><is><r><t>8</t></r><x:r><x:t>.01</x:t></x:r></is></c>
S33	8.01	strict	<si><r><t>8</t></r><x:r><x:t>.01</x:t></x:r></si>
I4	reject	<c r="C9"><v xmlns="http://purl.oclc.org/ooxml/spreadsheetml/main">8</v></c>
I5	reject	strict	<c r="C9"><v xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main">8</v></c>
I6	reject	bare	<c r="C9"><v xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main">8</v></c>
I7	8	bare	<c r="C9"><v>8</v></c>
I8	reject	after	<x:autoFilter xmlns:x="http://purl.oclc.org/ooxml/spreadsheetml/main" ref="A1:C9"/>
P11	reject	<c r="C9" t="inlineStr"><is><r><extLst/><t>8</t></r></is></c>
P12	reject	<c r="C9" t="inlineStr"><is><t>8<extLst/></t></is></c>
P13	reject	<c r="C9" t="inlineStr"><is><r><rPr><extLst/></rPr><t>8</t></r></is></c>
P14	reject	<c r="C9" t="inlineStr"><is><r><rPr><b><extLst/></b></rPr><t>8</t></r></is></c>
P15	reject	<c r="C9" t="inlineStr"><is><t>8</t><rPh sb="0" eb="1"><extLst/><t>0</t></rPh></is></c>
P16	reject	<c r="C9"><f>4+4<extLst/></f><v>8</v></c>
P17	reject	after	<rPr><extLst><ext uri="urn:test"><x:t>.01</x:t></ext></extLst></rPr>
Q1	reject	prefix	<?xml?>
Q2	reject	prefix	<?xml version="1.0"?><?xml version="1.0"?>
Q3	reject	prefix	<?xml version="9"?>
Q4	reject	prefix	<?xml invalid?>
Q5	reject	suffix	<?xml version="1.0"?>
Q6	reject	<c r="C9"><v>8<?a:b?>.01</v></c>
Q7	8	prefix	<?xml version="1.0"?>
Q8	8	prefix	<?xml version = '1.0' encoding = 'UTF-8' standalone = 'yes' ?>
Q9	8	prefix	<?xml version="1.0" standalone="no"?><?xml-stylesheet type="text/xsl"?>
Q10	8.01	<c r="C9"><v>8<?abc data?>.01</v></c>
Q11	reject	prefix	<!--prior--><?xml version="1.0"?>
Q12	reject	prefix	<?xml version="1.0" encoding="8bad"?>
Q13	reject	prefix	<?xml version="1.0" standalone="yes" encoding="UTF-8"?>
Q14	reject	prefix	<?xml version="1.0" standalone="true"?>
Q15	reject	prefix	<?xml version="1.0" encoding="UTF-8" encoding="UTF-8"?>
Q16	reject	prefix	<?xml version="1.0" junk="x"?>
Q17	reject	prefix	<?xml version="1.0"standalone="no"?>
Q18	reject	prefix	<?xml version="1.0"?><?xml?>
Q19	8	suffix	<?after valid?>
Q20	reject	prefix	<?a:b?>
)xml";
