using System;
using System.Collections.Generic;
using Windows.UI.Xaml.Controls;

namespace ControlPanel.ViewModels;

internal sealed class TopicTree
{
    /// <summary>Levels shallower than this are expanded when created (SENG3030, Wednesday).</summary>
    private const int AutoExpandDepth = 2;

    private readonly IList<TreeViewNode> _roots;
    private readonly Dictionary<string, TreeViewNode> _nodes = new(StringComparer.Ordinal);
    private readonly HashSet<string> _topics = new(StringComparer.Ordinal);

    public TopicTree(IList<TreeViewNode> roots) => _roots = roots;

    public int TopicCount => _topics.Count;

    /// <summary>Adds a topic. Returns true if it had not been seen before.</summary>
    public bool Add(string topic)
    {
        if (!_topics.Add(topic))
            return false;

        var levels = topic.Split('/');
        var siblings = _roots;
        var path = string.Empty;
        for (var depth = 0; depth < levels.Length; depth++)
        {
            var name = levels[depth];
            path = depth == 0 ? name : $"{path}/{name}";
            if (!_nodes.TryGetValue(path, out var node))
            {
                node = new TreeViewNode { Content = name, IsExpanded = depth < AutoExpandDepth };
                InsertSorted(siblings, node, name);
                _nodes[path] = node;
            }
            siblings = node.Children;
        }
        return true;
    }

    public bool IsTopic(string path) => _topics.Contains(path);

    /// <summary>Number of discovered topics at or below <paramref name="path"/>.</summary>
    public int CountUnder(string path)
    {
        var prefix = path + "/";
        var count = 0;
        foreach (var topic in _topics)
            if (topic == path || topic.StartsWith(prefix, StringComparison.Ordinal))
                count++;
        return count;
    }

    /// <summary>Full topic path of a node, e.g. "SENG3030/Wednesday/tyang2896/sht30".</summary>
    public static string PathOf(TreeViewNode node)
    {
        var levels = new List<string>();
        // Root nodes have Depth 0; their Parent is TreeView's hidden root (Depth -1).
        for (var current = node; current is not null && current.Depth >= 0; current = current.Parent)
            levels.Add(current.Content as string ?? string.Empty);
        levels.Reverse();
        return string.Join("/", levels);
    }

    private static void InsertSorted(IList<TreeViewNode> siblings, TreeViewNode node, string name)
    {
        var index = 0;
        while (index < siblings.Count &&
               string.Compare(siblings[index].Content as string, name, StringComparison.OrdinalIgnoreCase) < 0)
            index++;
        siblings.Insert(index, node);
    }
}
