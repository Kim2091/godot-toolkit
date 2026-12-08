# Remix Logic component catalogue

`lightspeed.trex.logic/*.ogn` are the component schemas of RTX Remix's logic graphs, copied unchanged from
[RemixProjGroup/dxvk-remix](https://github.com/RemixProjGroup/dxvk-remix) `dev` at `e79177d6`
(`src/ogn/lightspeed.trex.logic/`). The runtime writes them from its component registry and a unit test keeps them
equal to the C++ (`tests/rtx/unit/test_graph_documentation.cpp`). 70 components: the upstream set plus
`GameValueReadBool` and `GameValueReadNumber`, which upstream RTX Remix does not have.

OpenToolkit's logic model (`native/logic.h`) reads this folder when no other catalogue is given. To update, copy the
folder of a newer runtime over it. MIT licence of the runtime: `LICENSE-dxvk-remix.txt`.

What an `.ogn` file does not say, and the toolkit therefore cannot check: a property's old USD names, the enum values
behind the tokens, and which combinations of flexible types a component accepts.
