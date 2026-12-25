"""Read target CFLAGS without importing or executing the kernel builder."""
import ast
from pathlib import Path


def kernel_flags(root):
    root = Path(root).resolve()
    tree = ast.parse((root / 'scripts/build_kernel.py').read_text())
    # ROOT is the builder's directory-derived path, never an expression to eval.
    constants = {'ROOT': root}
    flags = None
    for node in tree.body:
        if not (isinstance(node, ast.Assign) and len(node.targets) == 1 and
                isinstance(node.targets[0], ast.Name)):
            continue
        name = node.targets[0].id
        if name == 'CFLAGS':
            flags = node.value
            break
        if name != 'ROOT':
            try:
                constants[name] = ast.literal_eval(node.value)
            except (ValueError, TypeError):
                pass

    def literal(node):
        if isinstance(node, ast.JoinedStr):
            parts = []
            for part in node.values:
                if isinstance(part, ast.Constant) and isinstance(part.value, str):
                    parts.append(part.value)
                elif (isinstance(part, ast.FormattedValue) and isinstance(part.value, ast.Name)
                      and part.value.id in constants and part.conversion == -1
                      and part.format_spec is None):
                    parts.append(str(constants[part.value.id]))
                else:
                    raise ValueError('non-constant kernel flag')
            return ''.join(parts)
        return ast.literal_eval(node)

    if not isinstance(flags, ast.List):
        raise ValueError('kernel CFLAGS must be a list')
    result = [literal(node) for node in flags.elts]
    if not all(isinstance(flag, str) for flag in result):
        raise ValueError('kernel flags must be strings')
    return result
