def work(n):
    l = []
    i = 0
    while i < n:
        l.append(str(i) + "-x")
        i = i + 1
    return len(l)
print(work(200000))
