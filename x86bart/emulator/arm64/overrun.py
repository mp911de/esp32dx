STRING_CLOCKS = 18


def longest(translation):
    blocks, targets, paged = [], [], False
    with translation.open() as lines:
        for line in lines:
            word = line.split(None, 2)
            if not word:
                continue
            if word[0] == "segments":
                paged = not line.rstrip().endswith("flat32")
            elif word[0] == "block":
                targets = []
                blocks.append([int(word[1], 16), 0, targets, word[2].startswith("interp")])
            elif blocks and word[0] == "insn":
                blocks[-1][1] += 1
            elif blocks and word[0] == "rep":
                blocks[-1][1] += STRING_CLOCKS
            elif blocks and word[0] == "jump":
                targets.append(int(word[1].rstrip("!"), 16))
    if paged:
        return 0
    path = {}
    for key, clocks, targets, interpreted in sorted(blocks, reverse=True):
        path[key] = 0 if interpreted else clocks + max((path.get(to, 0) for to in targets if to > key), default=0)
    return max(path.values(), default=0)
