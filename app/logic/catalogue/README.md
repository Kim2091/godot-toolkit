# Remix Logic component catalogue

`lightspeed.trex.logic/*.ogn` are the component schemas of RTX Remix's logic graphs, copied unchanged from the Remix
Plus runtime's dev line (dxvk-remix branch `tmp/20261208-dev-batch` at `6312d34d`, ahead of
[RemixProjGroup/dxvk-remix](https://github.com/RemixProjGroup/dxvk-remix) `dev`; `src/ogn/lightspeed.trex.logic/`). The runtime writes them from its component
registry and a unit test keeps them equal to the C++ (`tests/rtx/unit/test_graph_documentation.cpp`). 80 components:
the 70 of `dev` at `e79177d6` (the upstream set plus `GameValueReadBool` and `GameValueReadNumber`, which upstream
RTX Remix does not have) and 10 newer Remix Plus ones: `RtxOptionWrite{Bool,Number,Vector2,Vector3,Color3,Color4}`,
`GameValueReadString` and `GameValueWrite{Bool,Number,String}`. Upstream RTX Remix has none of these 12; a graph
that uses them does not load there.

`remix-logic-catalogue.json` is the runtime's catalogue from the same commit (`src/ogn/remix-logic-catalogue.json`,
written by `rtx_graph_catalogue_writer.cpp`): the same components, `meta.features` (option writes, game value writes,
global graphs), every RTX option (1671 at that commit) with the class of write a graph may make to it (`blend`, `step`, `costly`,
`refused`) and the game value keys the runtime reads. The validator uses the options and keys to flag Rtx Option
Write components whose option is refused, of the wrong type, costly to change or unknown, and Game Value components
whose key the runtime does not read or reads as another type.

OpenToolkit's logic model (`native/logic.h`) reads this folder when no other catalogue is given. To update, copy
`src/ogn/lightspeed.trex.logic/*.ogn` and `src/ogn/remix-logic-catalogue.json` of a newer runtime over it. MIT licence
of the runtime: `LICENSE-dxvk-remix.txt`.

Two runtime switches, both off by default, gate what these components do: `rtx.graph.enableOptionWrites` (the Rtx
Option Write components write nothing without it) and `rtx.graph.enableGlobalGraphs` (graphs under
`/RootNode/logic` do not run without it). The validator notes both.

What an `.ogn` file does not say, and the toolkit therefore cannot check: a property's old USD names, the enum values
behind the tokens, and which combinations of flexible types a component accepts.
