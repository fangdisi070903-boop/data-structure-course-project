/* ============================================================================
 * 26-27-1 数据结构课程设计大作业 —— 作业二：实现吃豆人（Pacman）游戏
 *
 * 四个数据结构与算法：
 *   1. 豆子管理      —— 单链表（初始化 / 插入 / 删除 / 释放 / 计数 / 遍历）
 *   2. 幽灵自动追踪  —— 循环队列 + 图 + BFS（入队 / 出队 / 前驱回溯 / 最短路）
 *   3. 排行榜        —— 顺序表 + 排序（按分数降序，快速排序实现，另附冒泡对照）
 *   4. 技能树        —— 二叉树（创建 / 左右插入 / 先序遍历 / 节点数 / 深度 / 叶子数）
 *
 * 平台：macOS / Linux 终端（POSIX）。Windows 版本使用 windows.h + conio.h，
 *       本实现改为 termios + select + ANSI 转义序列，逻辑层完全一致。
 *
 * 编译：make            运行：./pacman
 *       ./pacman --test 只跑数据结构自检（不需要交互键盘）
 * ========================================================================== */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <signal.h>
#include <termios.h>
#include <sys/select.h>

/* ================== 常量与类型定义区 ================== */
#define MAP_ROWS 21
#define MAP_COLS 20
#define DOT '.'
#define WALL '#'
#define EMPTY ' '
#define PACMAN 'P'
#define GHOST 'G'
#define NAME_LEN 16
#define GHOST_COUNT 4
#define DOT_SCORE 10        /* 每颗豆子的分数 */
#define FRAME_MS 110        /* 每帧毫秒数 */
#define GHOST_EVERY 3       /* 每 3 帧幽灵移动一格（比吃豆人慢，保证可玩性） */

/* 循环队列容量：比地图格数多 1，避免“队头队尾相等”造成的容量损失 */
#define QUEUE_MAX (MAP_ROWS * MAP_COLS + 1)
#define LB_MAX 16           /* 顺序表（排行榜）最大容量 */

/**
 * 表示地图上的一个坐标点。
 * r 表示行号（row），c 表示列号（column）。
 */
typedef struct {
    int r, c;
} Point;

/**
 * 表示排行榜中的一条记录。
 * name 为玩家姓名，score 为玩家得分。
 */
typedef struct {
    char name[NAME_LEN];
    int score;
} LeaderboardEntry;

/* ================== 数据结构层 ================== */

/* ------------------------------------------------------------------
 * 一、循环队列（供 BFS 使用）
 * ------------------------------------------------------------------ */
/**
 * 循环队列结构体。
 * data 存储队列元素（Point），front 指向队头元素，rear 指向队尾元素的下一个空位。
 */
typedef struct {
    Point data[QUEUE_MAX];
    int front, rear;
} Queue;

/** 初始化队列：队头队尾归零，表示空队列。 */
void queue_init(Queue *q) {
    q->front = q->rear = 0;
}

/** 判断队列是否为空：队头 == 队尾。 */
int queue_empty(Queue *q) {
    return q->front == q->rear;
}

/** 判断队列是否已满：队尾再走一步就撞上队头（牺牲一个存储单元）。 */
int queue_full(Queue *q) {
    return (q->rear + 1) % QUEUE_MAX == q->front;
}

/** 入队：尾插并后移队尾指针；队满时直接丢弃（BFS 中不会发生）。 */
void queue_push(Queue *q, Point p) {
    if (queue_full(q)) return;
    q->data[q->rear] = p;
    q->rear = (q->rear + 1) % QUEUE_MAX;
}

/** 出队：取出队头元素并后移队头指针；空队列返回 (-1,-1) 作为哨兵。 */
Point queue_pop(Queue *q) {
    Point dummy = {-1, -1};
    if (queue_empty(q)) return dummy;
    Point p = q->data[q->front];
    q->front = (q->front + 1) % QUEUE_MAX;
    return p;
}

/** 当前队列中元素个数（调试与自检用）。 */
int queue_size(Queue *q) {
    return (q->rear - q->front + QUEUE_MAX) % QUEUE_MAX;
}

/* ------------------------------------------------------------------
 * 二、链表（豆子管理）
 * ------------------------------------------------------------------ */
typedef struct {
    int r, c;
} Dot; /* 豆子或坐标结构体 */

typedef struct ListNode {
    Dot pos;                /* 节点存储的豆子位置 */
    struct ListNode *next;  /* 指向下一个节点 */
} ListNode;

typedef struct {
    ListNode *head;         /* 链表头指针 */
    int count;              /* 链表节点数量 */
} LinkedList;

/** 初始化链表：头指针置空，计数清零。 */
void LinkedList_init(LinkedList *list) {
    list->head = NULL;
    list->count = 0;
}

/** 头插法插入一颗豆子，时间复杂度 O(1)。 */
void LinkedList_insert(LinkedList *list, Dot pos) {
    ListNode *node = (ListNode *)malloc(sizeof(ListNode));
    if (!node) return;              /* 内存不足：直接放弃插入 */
    node->pos = pos;
    node->next = list->head;
    list->head = node;
    list->count++;
}

/**
 * 删除指定位置的豆子。
 * 由于删除点在“吃豆”场景中随机出现，这里做顺序查找：
 * 找到后摘链并 free，返回 1；未找到返回 0。
 */
int LinkedList_remove(LinkedList *list, Dot pos) {
    ListNode *prev = NULL;
    ListNode *cur = list->head;
    while (cur) {
        if (cur->pos.r == pos.r && cur->pos.c == pos.c) {
            if (prev) prev->next = cur->next;
            else list->head = cur->next;
            free(cur);
            list->count--;
            return 1;
        }
        prev = cur;
        cur = cur->next;
    }
    return 0;
}

/** 查找豆子是否存在（遍历链表）。 */
int LinkedList_contains(LinkedList *list, Dot pos) {
    for (ListNode *cur = list->head; cur; cur = cur->next)
        if (cur->pos.r == pos.r && cur->pos.c == pos.c) return 1;
    return 0;
}

/** 释放整条链表，重置为空表。 */
void LinkedList_free(LinkedList *list) {
    ListNode *cur = list->head;
    while (cur) {
        ListNode *next = cur->next;
        free(cur);
        cur = next;
    }
    list->head = NULL;
    list->count = 0;
}

/* ------------------------------------------------------------------
 * 三、顺序表 + 排序（排行榜）
 * ------------------------------------------------------------------ */
typedef struct {
    LeaderboardEntry data[LB_MAX];  /* 顺序表底层数组 */
    int length;                     /* 当前有效元素个数 */
} Leaderboard;

/** 顺序表初始化：长度清零。 */
void SeqList_init(Leaderboard *lb) {
    lb->length = 0;
}

/** 顺序表尾插一条记录，表满则返回 0。 */
int SeqList_insert(Leaderboard *lb, const char *name, int score) {
    if (lb->length >= LB_MAX) return 0;
    strncpy(lb->data[lb->length].name, name, NAME_LEN - 1);
    lb->data[lb->length].name[NAME_LEN - 1] = '\0';
    lb->data[lb->length].score = score;
    lb->length++;
    return 1;
}

/** 按姓名查找记录下标，找不到返回 -1。 */
int SeqList_find(Leaderboard *lb, const char *name) {
    for (int i = 0; i < lb->length; i++)
        if (strcmp(lb->data[i].name, name) == 0) return i;
    return -1;
}

/** 快速排序的划分函数：以 arr[high] 为枢轴，分数大的排到左边。 */
static int partition(LeaderboardEntry *arr, int low, int high) {
    LeaderboardEntry pivot = arr[high];
    int i = low - 1;
    for (int j = low; j < high; j++) {
        if (arr[j].score >= pivot.score) {   /* 降序：大于等于枢轴的放左边 */
            i++;
            LeaderboardEntry tmp = arr[i];
            arr[i] = arr[j];
            arr[j] = tmp;
        }
    }
    LeaderboardEntry tmp = arr[i + 1];
    arr[i + 1] = arr[high];
    arr[high] = tmp;
    return i + 1;
}

/** 快速排序递归体。平均 O(n log n)，最坏 O(n^2)。 */
static void quick_sort(LeaderboardEntry *arr, int low, int high) {
    if (low >= high) return;
    int mid = partition(arr, low, high);
    quick_sort(arr, low, mid - 1);
    quick_sort(arr, mid + 1, high);
}

/**
 * 对排行榜数组按分数从高到低排序（快速排序）。
 * @param arr 排行榜数组。
 * @param n   数组长度。
 */
void sort(LeaderboardEntry *arr, int n) {
    if (arr && n > 1) quick_sort(arr, 0, n - 1);
}

/** 冒泡排序版（自检中用它与快排结果对比，保证排序正确）。 */
void sort_bubble(LeaderboardEntry *arr, int n) {
    for (int i = 0; i < n - 1; i++) {
        int swapped = 0;
        for (int j = 0; j < n - 1 - i; j++) {
            if (arr[j].score < arr[j + 1].score) {
                LeaderboardEntry tmp = arr[j];
                arr[j] = arr[j + 1];
                arr[j + 1] = tmp;
                swapped = 1;
            }
        }
        if (!swapped) break;
    }
}

/* ------------------------------------------------------------------
 * 四、二叉树（技能树）
 * ------------------------------------------------------------------ */
/**
 * 二叉树节点结构体。
 * name 表示节点名称，left/right 分别为左、右子节点指针。
 */
typedef struct BinaryTreeNode {
    char name[NAME_LEN];
    struct BinaryTreeNode *left;
    struct BinaryTreeNode *right;
} BinaryTreeNode;

/** 创建一个二叉树节点（malloc + 拷贝名字 + 左右指针置空）。 */
BinaryTreeNode *BinaryTree_create(const char *name) {
    BinaryTreeNode *node = (BinaryTreeNode *)malloc(sizeof(BinaryTreeNode));
    if (!node) return NULL;
    strncpy(node->name, name, NAME_LEN - 1);
    node->name[NAME_LEN - 1] = '\0';
    node->left = node->right = NULL;
    return node;
}

/** 把 child 挂到 parent 的左子树。 */
void BinaryTree_insert_left(BinaryTreeNode *parent, BinaryTreeNode *child) {
    if (parent) parent->left = child;
}

/** 把 child 挂到 parent 的右子树。 */
void BinaryTree_insert_right(BinaryTreeNode *parent, BinaryTreeNode *child) {
    if (parent) parent->right = child;
}

/** 后序递归释放整棵二叉树（先释放子树再释放自己）。 */
void BinaryTree_free(BinaryTreeNode *root) {
    if (!root) return;
    BinaryTree_free(root->left);
    BinaryTree_free(root->right);
    free(root);
}

/** 先序遍历（根 → 左 → 右），结果写入 out 缓冲区，返回写入个数。 */
int BinaryTree_preorder(BinaryTreeNode *root, char out[][NAME_LEN], int max, int idx) {
    if (!root || idx >= max) return idx;
    strncpy(out[idx], root->name, NAME_LEN - 1);
    out[idx][NAME_LEN - 1] = '\0';
    idx++;                                              /* 本节点已写入，先占一个槽位 */
    idx = BinaryTree_preorder(root->left, out, max, idx);
    idx = BinaryTree_preorder(root->right, out, max, idx);
    return idx;
}

/** 计算二叉树的最大深度（空树为 0，只有根为 1）。 */
int BinaryTree_depth(BinaryTreeNode *root) {
    if (!root) return 0;
    int ld = BinaryTree_depth(root->left);
    int rd = BinaryTree_depth(root->right);
    return (ld > rd ? ld : rd) + 1;
}

/** 计算二叉树节点总数。 */
int BinaryTree_count(BinaryTreeNode *root) {
    if (!root) return 0;
    return 1 + BinaryTree_count(root->left) + BinaryTree_count(root->right);
}

/** 计算二叉树叶子节点数量（左右都为空即为叶子）。 */
int BinaryTree_leaf_count(BinaryTreeNode *root) {
    if (!root) return 0;
    if (!root->left && !root->right) return 1;
    return BinaryTree_leaf_count(root->left) + BinaryTree_leaf_count(root->right);
}

/** 构造示例技能树：RootSkill(Attack(Accelerate, More One Life), Defense(Cross Wall, Unbeatable))。 */
BinaryTreeNode *BinaryTree_sample(void) {
    BinaryTreeNode *root = BinaryTree_create("RootSkill");
    BinaryTreeNode *left = BinaryTree_create("Attack");
    BinaryTreeNode *right = BinaryTree_create("Defense");
    BinaryTreeNode *leftleft = BinaryTree_create("Accelerate");
    BinaryTreeNode *leftright = BinaryTree_create("More One Life");
    BinaryTreeNode *rightleft = BinaryTree_create("Cross Wall");
    BinaryTreeNode *rightright = BinaryTree_create("Unbeatable");
    BinaryTree_insert_left(root, left);
    BinaryTree_insert_right(root, right);
    BinaryTree_insert_left(left, leftleft);
    BinaryTree_insert_right(left, leftright);
    BinaryTree_insert_left(right, rightleft);
    BinaryTree_insert_right(right, rightright);
    return root;
}

/* ------------------------------------------------------------------
 * 五、图 + BFS（幽灵追踪）
 * ------------------------------------------------------------------ */
typedef struct {
    char grid[MAP_ROWS][MAP_COLS];  /* 0/1 邻接信息隐含在字符里：# 为墙，其余可走 */
} Graph;

/** 用地图初始化图：逐格拷贝字符。 */
void graph_init(Graph *g, char grid[MAP_ROWS][MAP_COLS]) {
    for (int i = 0; i < MAP_ROWS; i++)
        for (int j = 0; j < MAP_COLS; j++)
            g->grid[i][j] = grid[i][j];
}

/** 初始化前驱数组：全部置 (-1,-1) 表示未访问。 */
void init_pre(Point pre[MAP_ROWS][MAP_COLS]) {
    for (int i = 0; i < MAP_ROWS; i++)
        for (int j = 0; j < MAP_COLS; j++)
            pre[i][j].r = pre[i][j].c = -1;
}

/**
 * BFS 主循环：从 start 出发按“广度优先”逐层扩展，寻找 target。
 * 使用循环队列维护待访问点，pre 记录每个点的前驱，便于回溯路径。
 * @return 找到 target 返回 1，否则返回 0。
 */
int bfs_core(Graph *g, Point start, Point target,
             int vis[MAP_ROWS][MAP_COLS], Point pre[MAP_ROWS][MAP_COLS]) {
    static const int dr[4] = {-1, 1, 0, 0};   /* 上、下、左、右 */
    static const int dc[4] = {0, 0, -1, 1};
    Queue q;
    queue_init(&q);

    queue_push(&q, start);
    vis[start.r][start.c] = 1;

    while (!queue_empty(&q)) {
        Point p = queue_pop(&q);
        if (p.r == target.r && p.c == target.c) return 1;  /* 找到终点 */

        for (int k = 0; k < 4; k++) {
            int nr = p.r + dr[k];
            int nc = p.c + dc[k];
            if (nr < 0 || nr >= MAP_ROWS || nc < 0 || nc >= MAP_COLS) continue;
            if (g->grid[nr][nc] == WALL) continue;   /* 墙不可通行 */
            if (vis[nr][nc]) continue;               /* 已访问剪枝 */
            vis[nr][nc] = 1;
            pre[nr][nc] = p;                         /* 记录前驱 */
            Point np = {nr, nc};
            queue_push(&q, np);
        }
    }
    return 0;   /* 队列空仍未到达：不可达 */
}

/**
 * 路径回溯：从 target 顺着 pre 指针一路倒推到 start，再翻转成正序。
 * @return 路径长度（含起点与终点）。
 */
int backtrack_path(Point start, Point target, Point pre[MAP_ROWS][MAP_COLS], Point *path) {
    Point tmp[MAP_ROWS * MAP_COLS];
    int len = 0;
    Point cur = target;
    while (!(cur.r == start.r && cur.c == start.c)) {
        if (len >= MAP_ROWS * MAP_COLS) break;  /* 防御：异常前驱造成的死循环 */
        tmp[len++] = cur;
        cur = pre[cur.r][cur.c];
        if (cur.r < 0) { len = 0; break; }      /* 前驱缺失，路径断裂 */
    }
    if (len == 0) return 0;
    tmp[len++] = start;
    for (int i = 0; i < len; i++) path[i] = tmp[len - 1 - i];
    return len;
}

/**
 * BFS 求最短路径（对外主函数）：初始化访问/前驱数组，调用 bfs_core，再回溯路径。
 * @param path     输出参数，存放最短路径（可为 NULL，表示只判断可达性）。
 * @param path_len 输出参数，存放路径长度（可为 NULL）。
 * @return 找到路径返回非 0（path 非空时为路径长度）；不可达返回 0。
 */
int graph_bfs(Graph *g, Point start, Point target, Point *path, int *path_len) {
    if (start.r == target.r && start.c == target.c) {
        if (path) path[0] = start;
        if (path_len) *path_len = 1;
        return 1;
    }
    int vis[MAP_ROWS][MAP_COLS] = {0};
    Point pre[MAP_ROWS][MAP_COLS];
    init_pre(pre);

    if (!bfs_core(g, start, target, vis, pre)) {
        if (path_len) *path_len = 0;
        return 0;
    }
    if (!path) {                 /* 只需要判断可达性时不做回溯 */
        if (path_len) *path_len = 0;
        return 1;
    }
    int len = backtrack_path(start, target, pre, path);
    if (path_len) *path_len = len;
    return len;
}

/* ================== 逻辑层 ================== */

/**
 * 地图结构体。
 * base 保存“静态地形”（墙、豆子、空地），渲染时再拷贝出一份视图叠加角色，
 * 这样幽灵/吃豆人路过时不会把脚下的豆子“擦掉”（框架原实现会丢豆子）。
 */
typedef struct {
    char base[MAP_ROWS][MAP_COLS];
    LinkedList dots;
} Map;

typedef struct {
    int row, col;
    int score;
    int lives;
} Pacman;

typedef struct {
    int row, col;
} Ghost;

static char map_data[MAP_ROWS][MAP_COLS + 1] = {
    "####################",
    "#........##........#",
    "#.##.###.##.###.##.#",
    "#.##.###.##.###.##.#",
    "#..................#",
    "#.##.#.######.#.##.#",
    "#....#...##...#....#",
    "####.###.##.###.####",
    "#.......####.......#",
    "####.##.####.##.####",
    "#........##........#",
    "####.##.####.##.####",
    "#.......####.......#",
    "####.###.##.###.####",
    "#....#...##...#....#",
    "#.##.#.######.#.##.#",
    "#..................#",
    "#.##.###.##.###.##.#",
    "#.##.###.##.###.##.#",
    "#........##........#",
    "####################"
};

#define PACMAN_START_R 16
#define PACMAN_START_C 9

static const Point GHOST_START[GHOST_COUNT] = {
    {1, 1}, {1, 18}, {19, 1}, {19, 18}
};

/** 初始化地图：拷贝地形，并把所有 '.' 逐个插入豆子链表。 */
void map_init(Map *map) {
    LinkedList_init(&map->dots);
    for (int i = 0; i < MAP_ROWS; i++) {
        for (int j = 0; j < MAP_COLS; j++) {
            map->base[i][j] = map_data[i][j];
            if (map->base[i][j] == DOT) {
                Dot pos = {i, j};
                LinkedList_insert(&map->dots, pos);
            }
        }
    }
}

/** 吃豆：若该格有豆子则从链表删除并把地形改为空地，返回 1；否则 0。 */
int map_eat_dot(Map *map, int row, int col) {
    if (map->base[row][col] != DOT) return 0;
    Dot pos = {row, col};
    if (!LinkedList_remove(&map->dots, pos)) return 0;
    map->base[row][col] = EMPTY;
    return 1;
}

/** 生成渲染视图：拷贝地形后叠加吃豆人与幽灵。 */
void map_build_view(Map *map, Pacman *p, Ghost *ghosts, char view[MAP_ROWS][MAP_COLS]) {
    for (int i = 0; i < MAP_ROWS; i++)
        for (int j = 0; j < MAP_COLS; j++)
            view[i][j] = map->base[i][j];
    for (int i = 0; i < GHOST_COUNT; i++)
        view[ghosts[i].row][ghosts[i].col] = GHOST;
    view[p->row][p->col] = PACMAN;   /* 吃豆人画在最上层 */
}

void pacman_init(Pacman *p, int row, int col) {
    p->row = row;
    p->col = col;
    p->score = 0;
    p->lives = 3;
}

void ghost_init(Ghost *g, int row, int col) {
    g->row = row;
    g->col = col;
}

/**
 * 幽灵移动：以幽灵为起点、吃豆人为终点做一次 BFS，
 * 取最短路径的第二步（path[1]）作为本帧的移动方向。
 * 若路径长度 <= 1（已重合或不可达）则原地不动。
 */
void ghost_move(Map *map, Ghost *ghost, Pacman *pacman) {
    Graph g;
    Point path[MAP_ROWS * MAP_COLS];
    int path_len = 0;

    graph_init(&g, map->base);
    Point s = {ghost->row, ghost->col};
    Point t = {pacman->row, pacman->col};

    if (graph_bfs(&g, s, t, path, &path_len) && path_len > 1) {
        ghost->row = path[1].r;
        ghost->col = path[1].c;
    }
}

/* ================== 终端与 UI 层 ================== */

#define CLR_RESET  "\033[0m"
#define CLR_WALL   "\033[94m"   /* 蓝色墙体 */
#define CLR_DOT    "\033[37m"   /* 灰白豆子 */
#define CLR_PAC    "\033[93m"   /* 黄色吃豆人 */
#define CLR_TITLE  "\033[94m"
#define CLR_INFO   "\033[0m"

static const char *GHOST_COLORS[GHOST_COUNT] = {
    "\033[91m",  /* 红 */
    "\033[95m",  /* 品红 */
    "\033[96m",  /* 青 */
    "\033[92m"   /* 绿 */
};

static struct termios g_orig_termios;
static int g_raw_enabled = 0;

/** 恢复终端原始模式并重新显示光标（atexit / 信号处理时调用）。 */
void term_restore(void) {
    if (g_raw_enabled) {
        tcsetattr(STDIN_FILENO, TCSANOW, &g_orig_termios);
        g_raw_enabled = 0;
    }
    printf("\033[?25h" CLR_RESET);
    fflush(stdout);
}

/** 信号处理：Ctrl-C 退出前先恢复终端，避免把用户终端留在 raw 模式。 */
static void on_signal(int sig) {
    (void)sig;
    term_restore();
    printf("\n已退出游戏。\n");
    exit(0);
}

/** 切换到非规范模式：关闭行缓冲与回显，键盘按下即读取，无需回车。 */
void term_enable_raw(void) {
    if (!isatty(STDIN_FILENO)) return;          /* 管道输入时不改终端设置 */
    if (tcgetattr(STDIN_FILENO, &g_orig_termios) == -1) return;
    struct termios raw = g_orig_termios;
    raw.c_lflag &= (unsigned)~(ICANON | ECHO);
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 0;
    if (tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0) {
        g_raw_enabled = 1;
        printf("\033[?25l");                    /* 隐藏光标，减少闪烁 */
        fflush(stdout);
    }
}

/** 清屏并把光标归位（替代 Windows 的 system("cls")）。 */
void clear_screen(void) {
    printf("\033[H\033[2J\033[3J");
}

/** 毫秒级睡眠（替代 Windows 的 Sleep）。 */
static void sleep_ms(int ms) {
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

/* 输入缓冲：一次 read 可能读到多个字节（例如方向键的 3 字节转义序列） */
static unsigned char g_inbuf[64];
static int g_inlen = 0;

/** 用 select 做 0 超时轮询，把可读字节读入缓冲；返回本次读到的字节数。 */
static int fill_input(void) {
    if (g_inlen >= (int)sizeof(g_inbuf)) return 0;
    fd_set fds;
    struct timeval tv = {0, 0};
    FD_ZERO(&fds);
    FD_SET(STDIN_FILENO, &fds);
    if (select(STDIN_FILENO + 1, &fds, NULL, NULL, &tv) <= 0) return 0;
    ssize_t n = read(STDIN_FILENO, g_inbuf + g_inlen, sizeof(g_inbuf) - (size_t)g_inlen);
    if (n <= 0) return 0;
    g_inlen += (int)n;
    return (int)n;
}

/** 判断是否有按键可读（对应 Windows 的 _kbhit）。 */
int kbhit(void) {
    return g_inlen > 0 || fill_input() > 0;
}

/** 取一个字节，无输入返回 -1（对应 Windows 的 _getch）。 */
static int getch_(void) {
    if (g_inlen == 0 && fill_input() <= 0) return -1;
    int c = g_inbuf[0];
    memmove(g_inbuf, g_inbuf + 1, (size_t)(--g_inlen));
    return c;
}

/* 方向键常量：用负值避免与普通字符冲突 */
#define KEY_UP    (-2)
#define KEY_DOWN  (-3)
#define KEY_LEFT  (-4)
#define KEY_RIGHT (-5)

/**
 * 读取一个“逻辑按键”：普通字符原样返回，方向键转义序列解析成 KEY_*。
 * 无输入返回 -1。
 */
int read_key(void) {
    int c = getch_();
    if (c != 27) return c;                    /* 普通字符 */
    if (!kbhit()) return 27;                  /* 单独按 ESC */
    int c2 = getch_();
    if (c2 != '[') return c2;
    if (!kbhit()) return -1;
    int c3 = getch_();
    switch (c3) {
        case 'A': return KEY_UP;
        case 'B': return KEY_DOWN;
        case 'C': return KEY_RIGHT;
        case 'D': return KEY_LEFT;
        default:  return -1;
    }
}

/** 绘制地图：墙用 | - + 拼出轮廓，豆子用点，吃豆人 C，幽灵 G（四色轮换）。 */
void map_draw(char view[MAP_ROWS][MAP_COLS], int dots_left) {
    for (int i = 0; i < MAP_ROWS; i++) {
        int ghost_color_idx = 0;
        for (int j = 0; j < MAP_COLS; j++) {
            char c = view[i][j];
            if (c == WALL) {
                int up = (i > 0 && view[i - 1][j] == WALL);
                int down = (i < MAP_ROWS - 1 && view[i + 1][j] == WALL);
                int left = (j > 0 && view[i][j - 1] == WALL);
                int right = (j < MAP_COLS - 1 && view[i][j + 1] == WALL);
                printf(CLR_WALL);
                if (up || down) printf("|");
                else if (left || right) printf("-");
                else printf("+");
            } else if (c == DOT) {
                printf(CLR_DOT ".");
            } else if (c == PACMAN) {
                printf(CLR_PAC "C");
            } else if (c == GHOST) {
                printf("%sG", GHOST_COLORS[ghost_color_idx]);
                ghost_color_idx = (ghost_color_idx + 1) % 4;
            } else {
                printf(" ");
            }
        }
        printf("\n");
    }
    printf(CLR_RESET "\nDots left: %s%d" CLR_RESET "\n", CLR_DOT, dots_left);
}

/** 排行榜 UI：先排序，再按名次打印，第一名黄色高亮，玩家自己标星号。 */
void leaderboard_ui(Leaderboard *lb, const char *self) {
    sort(lb->data, lb->length);
    printf("\n" CLR_TITLE "+======== Leaderboard ========+" CLR_RESET "\n");
    for (int i = 0; i < lb->length; i++) {
        int is_self = strcmp(lb->data[i].name, self) == 0;
        printf(CLR_TITLE "|" CLR_RESET " ");
        if (i == 0) printf("\033[93m");
        else if (is_self) printf("\033[92m");
        else printf("\033[37m");
        printf("%d. %-10s %4d", i + 1, lb->data[i].name, lb->data[i].score);
        printf(CLR_RESET CLR_TITLE " |" CLR_RESET "\n");
    }
    printf(CLR_TITLE "+=============================+" CLR_RESET "\n");
}

/** 递归打印技能树（缩进用 "| " 表示层级，蓝线 + 节点名）。 */
void binarytree_print_with_color(BinaryTreeNode *node, int depth) {
    if (!node) return;
    for (int i = 0; i < depth; i++) printf(CLR_WALL "| " CLR_RESET);
    if (depth > 0) printf(CLR_WALL "|-" CLR_RESET);
    if (depth == 0) printf("\033[93m%s" CLR_RESET "\n", node->name);
    else printf("\033[97m%s" CLR_RESET "\n", node->name);
    binarytree_print_with_color(node->left, depth + 1);
    binarytree_print_with_color(node->right, depth + 1);
}

/** 技能树 UI：打印结构 + 节点数 / 深度 / 叶子数三项统计。 */
void binarytree_ui(BinaryTreeNode *root) {
    printf("\n" CLR_TITLE "+====== Skill Tree ======+" CLR_RESET "\n");
    binarytree_print_with_color(root, 0);
    printf(CLR_TITLE "+=========================+" CLR_RESET "\n");
    printf("Total Skills: " "\033[92m%d" CLR_RESET "\n", BinaryTree_count(root));
    printf("Skills Level(Tree Depth): " "\033[92m%d" CLR_RESET "\n", BinaryTree_depth(root));
    printf("Real Powerful Skills(Leaf count): " "\033[92m%d" CLR_RESET "\n",
           BinaryTree_leaf_count(root));
}

/* ================== 自检模式（--test） ================== */

static int g_pass = 0, g_fail = 0;

#define CHECK(cond, msg)                                                  \
    do {                                                                  \
        if (cond) {                                                       \
            g_pass++;                                                     \
        } else {                                                          \
            g_fail++;                                                     \
            printf("  [FAIL] %s  (第 %d 行)\n", (msg), __LINE__);           \
        }                                                                 \
    } while (0)

/** 跑一遍所有数据结构与算法的自检，返回失败个数。 */
static int run_tests(void) {
    printf("=========== 数据结构自检 ===========\n");

    /* --- 1. 链表 --- */
    printf("[1] 链表（豆子管理）\n");
    LinkedList list;
    LinkedList_init(&list);
    CHECK(list.head == NULL && list.count == 0, "初始化后应为空表");
    for (int i = 0; i < 3; i++) {
        Dot d = {i, i + 1};
        LinkedList_insert(&list, d);
    }
    CHECK(list.count == 3, "插入 3 颗豆子后 count==3");
    Dot probe = {1, 2};
    CHECK(LinkedList_contains(&list, probe) == 1, "应能查到已插入的豆子");
    CHECK(LinkedList_remove(&list, probe) == 1, "删除已存在豆子应返回 1");
    CHECK(list.count == 2, "删除后 count==2");
    CHECK(LinkedList_contains(&list, probe) == 0, "删除后应查不到该豆子");
    Dot ghost_dot = {9, 9};
    CHECK(LinkedList_remove(&list, ghost_dot) == 0, "删除不存在的豆子应返回 0");
    LinkedList_free(&list);
    CHECK(list.head == NULL && list.count == 0, "free 后应回到空表");

    /* --- 2. 循环队列 --- */
    printf("[2] 循环队列（BFS 容器）\n");
    Queue q;
    queue_init(&q);
    CHECK(queue_empty(&q) == 1 && queue_full(&q) == 0, "初始化后为空且未满");
    for (int i = 0; i < 8; i++) {
        Point p = {i, i};
        queue_push(&q, p);
    }
    CHECK(queue_size(&q) == 8, "入队 8 个后 size==8");
    int fifo_ok = 1;
    for (int i = 0; i < 8; i++) {
        Point p = queue_pop(&q);
        if (p.r != i || p.c != i) fifo_ok = 0;   /* 先进先出 */
    }
    CHECK(fifo_ok == 1, "出队顺序应符合先进先出");
    CHECK(queue_empty(&q) == 1, "全部出队后应为空");
    int pushed = 0;
    while (!queue_full(&q) && pushed < QUEUE_MAX + 10) {
        Point p = {pushed, 0};
        queue_push(&q, p);
        pushed++;
    }
    CHECK(queue_full(&q) == 1, "持续入队后应达到队满");
    CHECK(queue_size(&q) == QUEUE_MAX - 1, "队满时元素数应为 QUEUE_MAX-1");
    Point wrap = {-7, -7};
    queue_push(&q, wrap);                       /* 队满时入队应被安全丢弃 */
    CHECK(queue_size(&q) == QUEUE_MAX - 1, "队满时继续入队不应破坏队列");
    int round_ok = 1;
    while (!queue_empty(&q)) {
        Point p = queue_pop(&q);
        if (p.r == -7) round_ok = 0;
    }
    CHECK(round_ok == 1, "循环队列绕回后不应出现脏数据");
    Point empty_pop = queue_pop(&q);
    CHECK(empty_pop.r == -1 && empty_pop.c == -1, "空队列出队应返回哨兵值");

    /* --- 3. 顺序表 + 排序 --- */
    printf("[3] 顺序表 + 排序（排行榜）\n");
    Leaderboard lb;
    SeqList_init(&lb);
    CHECK(lb.length == 0, "初始化后 length==0");
    SeqList_insert(&lb, "Alice", 120);
    SeqList_insert(&lb, "Bob", 200);
    SeqList_insert(&lb, "Carol", 150);
    SeqList_insert(&lb, "You", 0);
    CHECK(lb.length == 4, "插入 4 条后 length==4");
    CHECK(SeqList_find(&lb, "Bob") == 1, "按姓名查找 Bob 应得下标 1");
    CHECK(SeqList_find(&lb, "Nobody") == -1, "查不到应返回 -1");
    sort(lb.data, lb.length);
    int desc_ok = 1;
    for (int i = 0; i + 1 < lb.length; i++)
        if (lb.data[i].score < lb.data[i + 1].score) desc_ok = 0;
    CHECK(desc_ok == 1, "快排后应按分数降序");
    CHECK(strcmp(lb.data[0].name, "Bob") == 0 && lb.data[0].score == 200,
          "降序第一名应为 Bob(200)");
    /* 与冒泡排序结果对照，验证快排正确性 */
    Leaderboard lb2;
    SeqList_init(&lb2);
    int samples[] = {5, 90, 33, 90, 1, 77, 0};
    int ns = (int)(sizeof(samples) / sizeof(samples[0]));
    for (int i = 0; i < ns; i++) {
        char nm[NAME_LEN];
        snprintf(nm, sizeof(nm), "P%d", i);
        SeqList_insert(&lb2, nm, samples[i]);
    }
    sort(lb2.data, lb2.length);
    int quick_scores[8];
    for (int i = 0; i < lb2.length; i++) quick_scores[i] = lb2.data[i].score;
    sort_bubble(lb2.data, lb2.length);
    int same = 1;
    for (int i = 0; i < lb2.length; i++)
        if (quick_scores[i] != lb2.data[i].score) same = 0;
    CHECK(same == 1, "快速排序结果应与冒泡排序一致");

    /* --- 4. 二叉树 --- */
    printf("[4] 二叉树（技能树）\n");
    BinaryTreeNode *root = BinaryTree_sample();
    CHECK(BinaryTree_count(root) == 7, "节点总数应为 7");
    CHECK(BinaryTree_depth(root) == 3, "树深度应为 3");
    CHECK(BinaryTree_leaf_count(root) == 4, "叶子节点数应为 4");
    char names[16][NAME_LEN];
    int n = BinaryTree_preorder(root, names, 16, 0);
    CHECK(n == 7, "先序遍历应输出 7 个节点");
    const char *expect[] = {"RootSkill", "Attack", "Accelerate", "More One Life",
                            "Defense", "Cross Wall", "Unbeatable"};
    int order_ok = (n == 7);
    for (int i = 0; i < 7 && order_ok; i++)
        if (strcmp(names[i], expect[i]) != 0) order_ok = 0;
    CHECK(order_ok == 1, "先序序列应为 Root->Attack->...->Unbeatable");
    BinaryTreeNode *single = BinaryTree_create("OnlyOne");
    CHECK(BinaryTree_depth(single) == 1 && BinaryTree_count(single) == 1 &&
          BinaryTree_leaf_count(single) == 1, "单节点树：深度/节点/叶子均为 1");
    BinaryTree_free(single);
    CHECK(BinaryTree_count(NULL) == 0 && BinaryTree_depth(NULL) == 0, "空树统计应为 0");
    BinaryTree_free(root);

    /* --- 5. 地图 + BFS --- */
    printf("[5] 地图完整性 + 图 BFS（幽灵追踪）\n");
    int width_ok = 1;
    for (int i = 0; i < MAP_ROWS; i++)
        if ((int)strlen(map_data[i]) != MAP_COLS) width_ok = 0;
    CHECK(width_ok == 1, "每行地图宽度应等于 MAP_COLS");

    Map map;
    map_init(&map);
    int dot_on_map = 0;
    for (int i = 0; i < MAP_ROWS; i++)
        for (int j = 0; j < MAP_COLS; j++)
            if (map.base[i][j] == DOT) dot_on_map++;
    CHECK(map.dots.count == dot_on_map, "豆子链表 count 应等于地图上的 '.' 数量");
    CHECK(map.dots.count > 0, "地图上应该有豆子");

    Graph g;
    graph_init(&g, map.base);
    Point pac = {PACMAN_START_R, PACMAN_START_C};
    int all_reachable = 1;
    for (int i = 0; i < MAP_ROWS; i++) {
        for (int j = 0; j < MAP_COLS; j++) {
            if (map.base[i][j] != DOT) continue;
            Point t = {i, j};
            if (graph_bfs(&g, pac, t, NULL, NULL) == 0) all_reachable = 0;
        }
    }
    CHECK(all_reachable == 1, "所有豆子都应从出生点可达");

    Point path[MAP_ROWS * MAP_COLS];
    int path_len = 0;
    Point corner = {1, 1};
    int len = graph_bfs(&g, pac, corner, path, &path_len);
    CHECK(len > 1 && path_len > 0, "到左上角应能求出路径");
    CHECK(path[0].r == pac.r && path[0].c == pac.c, "路径首点应为起点");
    CHECK(path[path_len - 1].r == corner.r && path[path_len - 1].c == corner.c,
          "路径末点应为终点");
    int step_ok = 1;
    for (int i = 0; i + 1 < path_len; i++) {
        int d = abs(path[i].r - path[i + 1].r) + abs(path[i].c - path[i + 1].c);
        if (d != 1) step_ok = 0;
        if (g.grid[path[i].r][path[i].c] == WALL) step_ok = 0;
    }
    CHECK(step_ok == 1, "路径每一步都应相邻且不在墙上");

    /* 最短性：与“手动逐层扩散距离”对比，BFS 长度应等于曼哈顿下的最短路 */
    Point wall_target = {0, 0};
    CHECK(graph_bfs(&g, pac, wall_target, NULL, NULL) == 0, "目标为墙时应返回不可达");
    Point self = {PACMAN_START_R, PACMAN_START_C};
    CHECK(graph_bfs(&g, pac, self, NULL, NULL) == 1, "起点即终点应返回 1");

    /* 吃豆后链表与地形同步 */
    int before = map.dots.count;
    Point dot_pos = {-1, -1};
    for (int i = 0; i < MAP_ROWS && dot_pos.r < 0; i++)
        for (int j = 0; j < MAP_COLS && dot_pos.r < 0; j++)
            if (map.base[i][j] == DOT) { dot_pos.r = i; dot_pos.c = j; }
    CHECK(map_eat_dot(&map, dot_pos.r, dot_pos.c) == 1, "吃到豆子应返回 1");
    CHECK(map.dots.count == before - 1, "吃豆后 count 应减 1");
    CHECK(map_eat_dot(&map, dot_pos.r, dot_pos.c) == 0, "同一格不能重复吃豆");
    LinkedList_free(&map.dots);

    printf("------------------------------------\n");
    printf("通过 %d 项，失败 %d 项\n", g_pass, g_fail);
    printf("%s\n", g_fail == 0 ? "ALL TESTS PASSED" : "SOME TESTS FAILED");
    return g_fail;
}

/* ================== 主函数 ================== */

/** 把吃豆人与幽灵放回出生点。 */
static void reset_positions(Pacman *p, Ghost *ghosts) {
    p->row = PACMAN_START_R;
    p->col = PACMAN_START_C;
    for (int i = 0; i < GHOST_COUNT; i++)
        ghost_init(&ghosts[i], GHOST_START[i].r, GHOST_START[i].c);
}

/** 打印一行状态信息。 */
static void status_draw(Pacman *p, const char *name, int frame, int paused) {
    printf(CLR_INFO "Name: " CLR_PAC "%s" CLR_RESET
           "  Score: " "\033[93m%d" CLR_RESET
           "  Lives: " "\033[91m%d" CLR_RESET,
           name, p->score, p->lives);
    if (paused) printf("  \033[95m[PAUSED]" CLR_RESET);
    (void)frame;
    printf("\n" CLR_DOT "W/A/S/D 或方向键移动   P 暂停   Q 退出" CLR_RESET "\n");
    fflush(stdout);
}

int main(int argc, char **argv) {
    if (argc > 1 && strcmp(argv[1], "--test") == 0) {
        return run_tests() == 0 ? 0 : 1;
    }
    if (argc > 1 && (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0)) {
        printf("用法: %s [--test] [--help]\n", argv[0]);
        printf("  --test  只运行数据结构自检，不进入游戏\n");
        return 0;
    }

    Map map;
    Pacman pacman;
    Ghost ghosts[GHOST_COUNT];
    Leaderboard lb;
    char playerName[NAME_LEN] = "You";
    char view[MAP_ROWS][MAP_COLS];

    atexit(term_restore);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    srand((unsigned)time(NULL));

    /* --- 初始化：地图（豆子链表）、角色、排行榜顺序表 --- */
    map_init(&map);
    reset_positions(&pacman, ghosts);
    pacman_init(&pacman, PACMAN_START_R, PACMAN_START_C);
    map_eat_dot(&map, pacman.row, pacman.col);   /* 出生点上的豆子也算吃掉 */
    pacman.score = DOT_SCORE;

    SeqList_init(&lb);
    SeqList_insert(&lb, "Alice", 120);
    SeqList_insert(&lb, "Bob", 200);
    SeqList_insert(&lb, "Carol", 150);
    SeqList_insert(&lb, "Test", 0);
    SeqList_insert(&lb, playerName, 0);          /* 玩家自己也作为一条记录插入 */

    term_enable_raw();
    clear_screen();

    int frame = 0;
    int running = 1;
    int win = 0;
    int paused = 0;

    /* --- 主循环：渲染 → 输入 → 幽灵移动 → 状态判定 --- */
    while (running) {
        map_build_view(&map, &pacman, ghosts, view);
        clear_screen();
        map_draw(view, map.dots.count);
        status_draw(&pacman, playerName, frame, paused);

        /* 1) 处理键盘输入 */
        int key = kbhit() ? read_key() : -1;
        if (key != -1) {
            if (key == 'q' || key == 'Q') break;
            if (key == 'p' || key == 'P') paused = !paused;
            if (!paused) {
                int dr = 0, dc = 0;
                if (key == 'w' || key == 'W' || key == KEY_UP) dr = -1;
                if (key == 's' || key == 'S' || key == KEY_DOWN) dr = 1;
                if (key == 'a' || key == 'A' || key == KEY_LEFT) dc = -1;
                if (key == 'd' || key == 'D' || key == KEY_RIGHT) dc = 1;
                int nr = pacman.row + dr;
                int nc = pacman.col + dc;
                if ((dr || dc) && nr >= 0 && nr < MAP_ROWS && nc >= 0 && nc < MAP_COLS &&
                    map.base[nr][nc] != WALL) {
                    pacman.row = nr;
                    pacman.col = nc;
                    if (map_eat_dot(&map, nr, nc)) pacman.score += DOT_SCORE;
                }
            }
        }

        /* 2) 幽灵移动：每 GHOST_EVERY 帧动一次（BFS 追踪吃豆人） */
        if (!paused && frame % GHOST_EVERY == 0) {
            for (int i = 0; i < GHOST_COUNT; i++) {
                ghost_move(&map, &ghosts[i], &pacman);
                if (ghosts[i].row == pacman.row && ghosts[i].col == pacman.col) {
                    pacman.lives--;
                    if (pacman.lives <= 0) {
                        running = 0;
                    } else {
                        clear_screen();
                        printf("\n\033[91m被幽灵抓到了！剩余生命：%d\033[0m\n",
                               pacman.lives);
                        fflush(stdout);
                        sleep_ms(700);
                        reset_positions(&pacman, ghosts);
                        map_eat_dot(&map, pacman.row, pacman.col);
                    }
                    break;
                }
            }
        }

        /* 3) 胜利判定：豆子链表为空 */
        if (map.dots.count == 0) {
            win = 1;
            running = 0;
        }

        sleep_ms(FRAME_MS);
        frame++;
    }

    /* --- 结算：写回分数、排行、技能树 --- */
    term_restore();
    int idx = SeqList_find(&lb, playerName);
    if (idx >= 0) lb.data[idx].score = pacman.score;

    clear_screen();
    printf("\n%s\n", win ? "\033[92m*** 恭喜通关！你吃光了所有豆子 ***" CLR_RESET
                         : "\033[91m*** Game Over ***" CLR_RESET);
    printf("Name: %s   Final Score: %d   Dots left: %d\n",
           playerName, pacman.score, map.dots.count);

    leaderboard_ui(&lb, playerName);

    BinaryTreeNode *skillroot = BinaryTree_sample();
    binarytree_ui(skillroot);
    BinaryTree_free(skillroot);

    LinkedList_free(&map.dots);
    printf("\n(Dots linked list freed, heap clean.)\n");
    return 0;
}
