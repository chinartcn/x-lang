env = {}
while True:
    src = input("x> ")
    if src == "quit":
        break
    mode = "eval" if src.startswith("?") else "exec"
    body = src[1:] if mode == "eval" else src
    _code = compile(body, "<stdin>", mode)
    if mode == "eval":
        print(eval(_code, env))
    else:
        exec(_code, env)
