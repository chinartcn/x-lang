def work(n):
    l = []
    i = 0
    while i < n:
        l.append(i)
        i = i + 1
    return len(l)
print(work(2000000))
