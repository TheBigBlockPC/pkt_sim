# Agent B: parser implementation handoff

Implement a new parser using only the behavioral documentation in this package
and independently selected public library documentation. This package is written
by the analysis side (Agent A). It contains format requirements and data-model
observations, not the original application's source, disassembly, decompiler
output, or Agent A's parser implementation.

Read these four files:

1. `README.md` — task scope and boundary.
2. `file-format.md` — byte-level input/output behavior and compatibility profiles.
3. `xml-data-model.md` — serialized field meanings and preservation requirements.
4. `activity-format.md` — activity containers and snapshot roles.

Create your own implementation structure, APIs, naming, tests, and error handling.
Use a maintained cryptographic implementation for the specified cipher/mode when
available. Do not reconstruct a program's internal classes or control flow.

Expected capabilities:

- Accept the documented authenticated, legacy, and plain-document input profiles.
- Return the complete decompressed payload and an ordered representation of the
  XML data, retaining unknown sections and repeated sibling elements.
- Expose device identities, saved logical positions, cable endpoint references,
  interface labels, configurations, and ordered activity snapshots as derived
  views; retain all other data for future interpretation.
- Distinguish an authenticated input from a legacy/plain input. Report malformed
  data without fabricating missing content.
- Treat embedded scripts, HTML, object paths, certificates and file-system objects
  as inert serialized data.

The byte formulas and constants are interoperability requirements communicated by
Agent A. They are not copied executable code. XML examples describe serialized
input structures; serialized `class` attribute values are data discriminators,
not instructions to reproduce any original implementation classes.

The documented observations are bounded to the investigated application profile
and examples. Unknown comparator enums, historical migrations, and optional
opaque streams remain unknown. Do not invent behavior for them.

Agent A retains the investigation, original fixtures, and an implementation used
for analysis outside this package. Ask Agent A for additional behavior
clarifications or input/output expectations through written specifications.
Do not inspect that material or reuse its implementation/tests.

This package is intended for a fresh Agent B session with no inherited analysis
conversation. Give that session a separate workspace containing only these files.
The package defines a technical information boundary; it is not a legal opinion.
