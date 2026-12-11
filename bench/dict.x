def work(n):
    d = {}
    i = 0
    while i < n:
        d[i] = i * 2
        i = i + 1
    s = 0
    i = 0
    while i < n:
        s = s + d[i]
        i = i + 1
    return s
print(work(500000))
